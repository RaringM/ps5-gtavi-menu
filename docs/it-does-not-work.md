# It does not work

## Play without the menu

1. Close GTA VI.
2. Turn off [automatic start](automatic-start.md) if you use it.
3. Restart the PS5, and do not start the menu.

With Payload Manager you can end the menu instead of restarting: with the game closed, open **Active Processes** and
choose **Kill** beside `gtavi-menu.elf`.

Your settings stay in `/data/GTAVIMenu` for the next time.

## No notification appears

When the file starts, the PS5 shows **GTAVIMenu v0.1.0 daemon up**. If you do not see it:

- **Connection refused or timed out:** elfldr is not running, or the address or the port is wrong. The port is 9021.
- **The file was sent, but nothing happens:** go into the game anyway. The menu can be running without the notification.
  If it does not load either, restart the PS5, start elfldr again and send the file once more. If it still does not
  start, [download it again and check it](install.md#check-the-download).

To be sure, look at the end of the log `/data/GTAVIMenu/daemon.log`. Each start adds a line with `started pid`.
The log is on the PS5. To read it, run an FTP server on the PS5 and open the file from a computer.

## GTAVIMenu is already running

The menu is already waiting for the game, so you do not need to send it again. Just load the game.

If you wanted to start a new version, restart the PS5 first. If the old version comes back by itself, look for a second copy
in your [automatic start](automatic-start.md) or on a USB drive.

## The menu does not load in the game

Stay in the world for about ten seconds without switching to another app. If nothing appears, see what is on the display:

| On the display | What to do |
| --- | --- |
| **this game version is not supported** | The menu needs [PPSA38500, version 01.002.001](install.md#before-you-start). If you have both, keep waiting: it may still load. If it does not, another mod may be in the game. Restart the PS5 and start only this menu. |
| **GTAVIMenu needs kstuff.** | Close GTA VI, start kstuff, then start GTA VI again. |
| **GTAVIMenu could not verify GTA VI 01.002.001.** | Only the [experimental edition](install.md#before-you-start) can show this. The menu could not confirm that your game is the one it knows, so it stays off. Nothing in the game was changed. |
| **GTAVIMenu stopped partway through loading.** | Close GTA VI and start it again. The menu loads again by itself. |
| **GTAVIMenu could not load. See daemon.log.** | Restart the game. If you see it again, restart the PS5 and start the menu once more. |
| **GTAVIMenu loaded.** and more text | The menu works, but it has a problem with one of your [settings files](settings-files.md#when-the-menu-leaves-a-file-alone). |
| nothing | Check the [edition and the version](install.md#before-you-start) of your game. If both are right, close GTA VI and start it again. |

The log `/data/GTAVIMenu/daemon.log` can say more. Its newest lines are at the end:

| In the log | What it means |
| --- | --- |
| `frame hook already present` | Another mod or an earlier copy of the menu is in the game. Restart the PS5 and start only this menu. |
| `prologue mismatch` | This is another version of the game, or another mod changed it. |
| `arm FAILED` | The menu found something it did not expect and did not finish loading. Restart the game. If it comes again, restart the PS5 and start only this menu. |
| `lock: cannot open` | The menu could not write to its folder. Check the free space of the PS5. |

## The buttons do nothing

Hold **R1** first, then press **D-pad Left**. Pressing both at the same moment does not open the menu.

## A feature does not work

The row often says why. See [messages and problems](user-guide.md#messages-and-problems), and look in the
[feature list](feature-list.md) for its limits.

## Save pending does not go away

Wait a minute. If **Save pending** or **Catalog service not running** is still there, your last changes may be lost: write
down what you want to keep. Then close the game, restart the PS5 and start the menu once.

## The game crashes

[Play without the menu](#play-without-the-menu) and see if it still happens. If it does not, and you use **Keep Features
On**, one of those features may be the cause: close the game and set `keep_features_on = off` in
[`prefs.ini`](settings-files.md#edit-a-file) before you try the menu again.

## Reporting a problem

[Open a report](https://github.com/RaringM/ps5-gtavi-menu/issues/new?template=problem.yml) and tell us:

- the version of the menu, from the start notification
- the firmware of your PS5
- how you started the menu, for example with `nc` or Payload Manager
- what you did, what you expected and what happened
- whether other mods or payloads were running
- the end of the file `/data/GTAVIMenu/daemon.log`, and a picture of the screen if it helps

The log holds times, file names and technical numbers, and nothing about your account. Reports are public, so have a quick
look through it before you post it.

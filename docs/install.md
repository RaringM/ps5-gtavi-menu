# Install the menu

## Before you start

- Your PS5 is jailbroken and [elfldr](https://github.com/ps5-payload-dev/elfldr) is running.
- kstuff is running before you start the game.
- Your game is **PPSA38500**, version **01.002.001**. To see both, highlight GTA VI, press Options and choose
  Information. Turn off automatic updates for the game, because the menu needs this version.
- **PPSA01547** is experimental: no one here has tried this edition on 01.002.001. The menu compares all of the game's
  code with the code it knows once you are in the world, and loads only if they are the same. Wait for **GTAVIMenu
  loaded**. If you see **could not verify GTA VI 01.002.001** instead, the menu does not work with your copy.
- If you like, back up your save. Some [changes stay in it](user-guide.md#changes-that-stay-in-your-save).

The menu was tested on firmware 10.01 only. Other firmware may work, and we would like to
[hear how it went](it-does-not-work.md#reporting-a-problem). On 14.00 and newer it may crash the game or the console.

## Start it

You can do this while GTA VI is running or before you start it. Choose one way.

### From a computer

Download `gtavi-menu.elf` from [Releases](https://github.com/RaringM/ps5-gtavi-menu/releases). On Linux or a Mac, open a
terminal in the folder with the file and send it, with the IP address of your PS5 in place of `PS5-ADDRESS`:

```sh
nc PS5-ADDRESS 9021 < gtavi-menu.elf
```

If the terminal stays open after the notification appears, press Ctrl+C. On Windows, use Payload Manager,
or any program that sends a file to port 9021.

### With Payload Manager

1. Start [Payload Manager](https://github.com/itsPLK/ps5-payload-manager) on your PS5. Then open its page there, or in the
   browser of a phone or computer on the same network.
2. In **Settings**, turn on **Multiple Payload Sources**. Then choose **Manage Sources → Add Source** and enter:

   ```text
   https://raw.githubusercontent.com/RaringM/raring-payloads-mirror/main/payloads_v2.json
   ```

3. Under **Get Payloads**, install **ps5-gtavi-menu**. Then start it from the **Dashboard**.

## What you should see

1. A PS5 notification: **GTAVIMenu v0.1.0 daemon up**. The menu now waits for the game. If you do not see it, look at
   [No notification appears](it-does-not-work.md#no-notification-appears).
2. Go into the game. Do not close it while the menu is loading. After about ten seconds in the world you see
   **GTAVIMenu loaded**, and then a tip in the game with the buttons.
3. Hold **R1**, then press **D-pad Left**. The menu opens.

The menu loads again each time you start the game, until the PS5 restarts. After a restart, start the file once more or
[let it start automatically](automatic-start.md).

Next: [User guide](user-guide.md)

## Update the menu

1. If the game is running, wait in the menu until **Save pending** is gone. Then close GTA VI.
2. Download the new file, or update it in Payload Manager. If you keep a copy on your PS5, replace it.
3. Restart the PS5, because the old version runs until then.
4. Start the new file. The notification shows the new version.

Your settings, favorites and saved lists stay.

## Remove the menu

1. Close GTA VI.
2. Turn off [automatic start](automatic-start.md) if you use it, and delete the file if you keep it on your PS5.
3. Restart the PS5.

The folder `/data/GTAVIMenu` keeps your settings and lists. Delete it only if you do not want them anymore. Changes that
are already [in your save](user-guide.md#changes-that-stay-in-your-save) stay there.

## Check the download

This is optional. Download `SHA256SUMS` from the same release into the same folder, open a terminal there and run:

| Computer | Command |
| --- | --- |
| Linux | `sha256sum -c SHA256SUMS` |
| Mac | `shasum -a 256 -c SHA256SUMS` |
| Windows | `certutil -hashfile gtavi-menu.elf SHA256`, then compare the result with the line in `SHA256SUMS` |

If the check fails, download both files again.

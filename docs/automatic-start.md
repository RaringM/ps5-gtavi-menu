# Start the menu automatically

With this, you do not have to send the file again after each restart of the PS5. Use only **one** of these ways, and try the
menu [once by hand](install.md#start-it) first.

| You use | Turn it on | Turn it off |
| --- | --- | --- |
| [Payload Manager](https://github.com/itsPLK/ps5-payload-manager) | in **Autoload**, choose **Add Item to Sequence**, add the menu and turn Autoload on | remove the menu from the sequence |
| an autoloader with an `autoload.txt` | put `gtavi-menu.elf` in the same folder and add the line `gtavi-menu.elf` | delete that line |
| nexHEN, etaHEN or a similar app | use its own option to start a payload automatically | the same option |

If elfldr is in the same list, keep it last.

## Try it

Close GTA VI, restart the PS5 and run your jailbreak or autoloader as usual. The notification
[appears by itself](install.md#what-you-should-see).

If you see **GTAVIMenu is already running.**, a second copy is set to start. Remove one of them.

## Turn it off

Use the last column of the table, then restart the PS5, because the copy that is running stays until then. Rest mode does
not count as a restart.

Turn automatic start off before you update the game: the menu is only for version **01.002.001**.

[Update or remove the menu](install.md#update-the-menu)

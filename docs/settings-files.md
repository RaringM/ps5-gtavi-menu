# Settings files

You do not need these files to use the menu. This page is for editing them by hand, sharing your builds, or repairing a
file that a message names. To put every setting back, use **Settings > Reset Menu Settings**.

They are plain text files in `/data/GTAVIMenu` on your PS5.

| File | What it holds |
| --- | --- |
| `prefs.ini` | settings, the Keep Features On list, favorites |
| `places.ini`, `builds.ini`, `loadouts.ini`, `outfits.ini` | your saved lists: up to 32 places, and 8 of each of the others |
| `state.ini` | recent lists and what the menu remembers for itself |
| `menu-theme.ini` | your own colors, if you make this file; the menu only reads it, up to 8 KiB |
| `daemon.log` | the log |

## Edit a file

1. **Close the game.** While it runs, the menu can overwrite your edit.
2. Keep a copy of the folder.
3. Edit the file and start the game again.

`prefs.ini` looks like this. The choices for a setting are after the `;`:

```ini
version = 7

[settings]
palette = midnight                 ; Palette: vice | charcoal | midnight | ocean | sunset | high-contrast
# menu_size = 100                  ; Size: 70 - 140, percent, steps of 5
spawn_delete_previous = on         ; Delete Previous Spawn: off | on
keep_features_on = on              ; Keep Features On: off | on

[features]
0x0101 = on                        ; God Mode (Player)

[favorites]
favorite = 0x0112                  ; No-Clip (Player)
```

- **A line that starts with `#`** shows the default. Remove the `#` to change the value. Delete the line to go back.
- **Numbers such as `0x0101`** stand for a feature. You do not have to look them up: mark the feature as a favorite, or turn
  it on while **Keep Features On** is on, and the menu writes the line with the name beside it.
- If a setting is there twice, the later line counts.
- The menu does not keep comments that you add.

## Saved lists

- **To share your builds,** send `builds.ini`. To add someone else's, paste their lines at the end of yours.
- A `name` line belongs to the line above it. The `part` and `slots` lines of a build belong to its `vehicle` line. Move,
  copy or delete them together.
- A name has up to 31 letters, or fewer with accents. Names you type in the menu lose their accents.
- A file whose last line has no line ending is read as usual. Before the menu saves over it, it keeps the first such
  copy beside it, for example `builds.original.ini`. If a copy to the console was cut short, look there for your text.
- If the menu cannot read a line, or a list is full, it moves the line to a file such as `places.rejected.ini` at the next
  save. Correct it there and paste it back soon, because a later save can replace that file.

## When the menu leaves a file alone

**SESSION ONLY** means that the menu found a problem in a file and does not write to it, so nothing in it is lost. Your
changes work, but only until you close the game.

A message at the start of the game names the file and often the line, for example "builds.ini line 3: entry belongs in
places.ini."

- **It names a line.** Close the game and move that line, with any `name`, `part` and `slots` lines below it, to the file it
  names.
  If the same entry is already there, delete the extra one.
- **It names no line.** Restart the game. If the message comes back, the file is damaged or too large: move it out of the
  folder, and the menu starts a new one.
- **It says that the file is from a newer version.** Update the menu.

**A build is marked Incomplete.** The menu could not read all its parts, so it does not use the build. Restart the game. If
the mark stays, close the game and correct the lines of that build. They may be in `builds.rejected.ini`. Put them back
under the build and delete its line `slots = 1024`.

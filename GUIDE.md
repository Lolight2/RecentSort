# RecentSort for PSP

RecentSort puts recently played titles first in each Game Categories folder and sorts the rest A-Z by filename. It works by changing timestamps only, so your games stay in place.

## Download and install (0.4.0-rc6)

Back up your games and plugin lists. Copy the contents of `CARD` to the root of your Memory Stick. On PSP Go, copy the contents of `INTERNAL` to internal storage and use `CARD` too if you play games from the card. The files are already named for each drive.

If you're updating, replace only the plugin files shown below and restart your PSP. Keep your history, settings and existing plugin list entries.

| Storage | File in `seplugins/RecentSort/` |
|---|---|
| PSP Go internal storage | `RecentSortEF0.prx` |
| PSP Go card or standard Memory Stick | `RecentSortMS0.prx` |

Choose the instructions for your custom firmware. Keep the other entries in your plugin lists. Use a plain text editor and create any missing files. Add each entry only once.

### PRO

Add the line for each volume to that volume's `VSH.TXT`, `GAME.TXT` and `POPS.TXT` in `seplugins`. On PSP Go internal storage use

```text
ef0:/seplugins/RecentSort/RecentSortEF0.prx 1
```

On a Memory Stick or Go external card use

```text
ms0:/seplugins/RecentSort/RecentSortMS0.prx 1
```

### ARK

Open `SEPLUGINS/PLUGINS.TXT` on each drive you want to sort. Add the three lines for that drive. If you use both drives on a PSP Go, put the `ms0:` entries on the card and the `ef0:` entries on internal storage. The XMB uses the first entry to sort your library. The other two record PSP and PS1 launches.

Memory Stick or PSP Go card

```text
vsh, ms0:/seplugins/RecentSort/RecentSortMS0.prx, on
game, ms0:/seplugins/RecentSort/RecentSortMS0.prx, on
pops, ms0:/seplugins/RecentSort/RecentSortMS0.prx, on
```

PSP Go internal storage

```text
vsh, ef0:/seplugins/RecentSort/RecentSortEF0.prx, on
game, ef0:/seplugins/RecentSort/RecentSortEF0.prx, on
pops, ef0:/seplugins/RecentSort/RecentSortEF0.prx, on
```

### Finish setup

Save the plugin lists, disconnect USB and restart the PSP.

**Startup may take longer** the first time you install RecentSort or after you add a large batch of games. Let the PSP finish building its game inventory. Subsequent startups should be faster. Wait for the scan to finish before launching a game. If the new order is not visible, restart the XMB once.

## Settings

To change the defaults, edit your existing `RecentSort.ini`. If you have none, copy the supplied file to `seplugins/RecentSort/` on one drive only. Prefer internal storage on a Go. Edit it as plain text and restart the XMB to apply it.

On a PSP Go both copies look in `seplugins/RecentSort/`. If internal storage has an INI, that folder wins, even if the card also has one. If only the card has an INI, both use the card. With neither INI, the plugin uses the defaults below and prefers the existing internal folder. It never writes or merges INIs. On other systems the data stays in the existing local RecentSort folder.

The default settings are shown below.

```ini
recent_count=3
sort_folders=0
fast_return=1
```

- **fast_return** is on by default. When you quit a game RecentSort already knows in a category, it can move up as the XMB opens. This works even if folder sorting is off. Set `fast_return=0` to check the whole library every time you quit a game. If the line is missing, the default still applies.
- The usual scan runs at startup, on PSP Go, in alphabetical-only mode and for games outside a category or new to RecentSort. Restart the XMB if other changes to your library haven't appeared yet.
- **recent_count** accepts 0 through 10. Set 0 for A-Z only, 1 for the last title, or 5 for the last five. The same number applies in every category. Increasing the number fills additional positions as you play. The plugin retains at least the last three launches per category even in A-Z mode.
- **sort_folders** accepts 0 or 1. Set 1 to also promote the actual `CAT_` folders when you play a game inside them. The same recent count applies to folders, with the remaining categories in A-Z order. Folder history starts when you enable the option. Folders with the same category name in `ISO` and `PSP/GAME` on one volume move together. Uncategorized titles have no parent category to promote. Folder sorting is experimental on hardware. Switching back to 0 restores the saved category folder times on the next successful XMB pass. Check the log before removing the plugin.
- Use one entry per setting. Blank lines and comments starting with `#` or `;` are fine. Duplicate keys, unknown settings, invalid values or files over 512 bytes stop the sorting pass. Fix the file or remove it to return to defaults if no other INI is present.

Game Categories Lite's timestamp ordering is used. Its category sort option can override modification-time order.

### Where logs and markers live

Each volume keeps its own history, original dates, markers and log inside one folder. The INI applies to both. Use these locations for `RecentSort.log` and the marker files below.

| Selected folder | Internal games | Card games |
|---|---|---|
| `ef0:/seplugins/RecentSort/` | Selected folder | `card/` inside it |
| `ms0:/seplugins/RecentSort/` | `internal/` inside it | Selected folder |

## Compatibility

- Compatible with [Game Categories Lite](https://github.com/codestation/gclite) (`category_lite.prx`, module version 1.5).
- The faster return was tested on a PSP-2000 before it became the default in RC6. PSP Go keeps its usual behavior. Earlier versions worked on PSP-1000, PSP-3000 and PSP-E1000.
- ARK on PSP Go and PS Vita remain untested.

Each drive supports up to 512 titles and 64 groups. Custom launchers may display a different order.

On PSP Go, quitting a PSP game within two seconds may leave it out of the list.

## Safety and recovery

- RecentSort never moves, renames, copies or deletes a game, and never writes to flash0/flash1.
- It changes only timestamps: ISO creation times, EBOOT title folder modification times, and, if enabled, category folder modification times. It stores every original timestamp before taking ownership of the order.
- Hold **R** while the plugin starts to skip it for that boot.

Use these marker files in the data folder listed above.

- `DISABLE.TXT` (empty) stops sorting for that volume without restoring timestamps. Remove it before attempting a restore.
- `RESTORE.TXT` returns original timestamps and makes the sorter stop acting. Create it in the volume's data folder and restart the XMB, with the relevant storage connected. Check `RecentSort.log` for both `timestamp_restore=0` and `folder_restore=0` before disabling or downgrading. Keep the marker in place until you want sorting to resume.
- `STRICT_PAUSE_GUARD.TXT` defers timestamp writes whenever Pause Game is active or its hibernation probe cannot be completed. By default timestamp-only sorting is permitted while a paused game is present.
- `GAME_LOGGING.TXT` turns on GAME/POPS logging (off by default). Create it in the same folder only when diagnosing a launch.

## Removal

1. Keep both drives connected. Remove any `DISABLE.TXT` before restoring. Create an empty `RESTORE.TXT` in each active data folder listed above. Restart the XMB without holding R.
2. Check each `RecentSort.log` for both `timestamp_restore=0` and `folder_restore=0`. Keep the restore markers in place. If either check fails, keep the journals and retry with both game folders available.
3. After successful restoration, remove only the RecentSort entries from the plugin lists and restart. Keep a backup of the data folders. Never transfer journals between drives.

Restore original timestamps before moving or renaming games or categories. If sorting stops after moving the INI, return it to its original location. If both inventory slots are unreadable, use a matching backup.

## License and source

Copyright (c) 2026 RecentSort contributors. Distributed under the GNU GPL version 3 only. See `LICENSE` and the [matching source download](https://github.com/Lolight2/RecentSort/releases/download/v0.4.0-rc6/RecentSort-0.4.0-rc6-source.zip).

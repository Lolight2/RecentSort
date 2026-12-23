<p align="center"><img src="assets/title.png" width="800" alt="RecentSort"></p>

<p align="center"><img src="assets/ai-disclosure.png" width="800" alt="AI Disclosure"></p>

I used Codex, Claude and Mistral to help develop and document this plugin.

<p align="center"><img src="assets/summary.png" width="800" alt="Summary"></p>

Keep your most recently played games at the top of each Game Categories folder. Choose how many to show, from 0 to 10. RecentSort sorts the rest alphabetically by ISO filename or EBOOT folder name.

**New in RC6** — Get back to the XMB faster after playing a game. Categories are also less likely to go missing when you return. PSP Go keeps its usual loading behavior.

<p align="center"><a name="instructions"></a><img src="assets/instructions.png" width="800" alt="Instructions"></p>

[Download RecentSort 0.4.0-rc6](https://github.com/Lolight2/RecentSort/releases/download/v0.4.0-rc6/RecentSort-0.4.0-rc6.zip)

**Back up your games and plugin lists first.** RecentSort changes timestamps to control the XMB order. It leaves the files in place. [Restore the original dates](GUIDE.md) before moving games or removing the plugin.

**Already using RecentSort?** Replace the plugin files on the drives you use and restart the PSP. Keep your settings and play history. Faster returns are on by default.

1. Unzip the download. Copy the contents of `CARD` to the root of your Memory Stick. On PSP Go, copy the contents of `INTERNAL` to internal storage and use `CARD` too if you play from both drives.
2. Follow the instructions for your custom firmware.

   **PRO** - Add the matching line to `VSH.TXT`, `GAME.TXT` and `POPS.TXT` in `seplugins` on each drive.

   Memory Stick or PSP Go card<br>
   `ms0:/seplugins/RecentSort/RecentSortMS0.prx 1`

   PSP Go internal storage<br>
   `ef0:/seplugins/RecentSort/RecentSortEF0.prx 1`

   **ARK** - Add the matching block to `SEPLUGINS/PLUGINS.TXT` on each drive.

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

3. Disconnect USB and restart the PSP. Let the XMB finish scanning, then play a game and return to see it move up. If the order has not changed, restart the XMB once.

**Startup may take longer** the first time you install RecentSort or after you add a large batch of games. Let the PSP finish building its game inventory. Subsequent startups should be faster.

See the [user guide](GUIDE.md) to change how many games appear first, sort category folders or restore timestamps.

<p align="center"><img src="assets/compatibility.png" width="800" alt="Compatibility"></p>

- Compatible with [Game Categories Lite](https://github.com/codestation/gclite) (`category_lite.prx`, module version 1.5).
- Faster returns are enabled on PSP-1000, PSP-2000, PSP-3000 and PSP-E1000 for games RecentSort already knows in a category. PSP Go still checks both drives as usual.
- ARK on PSP Go and PS Vita remain untested.

Each drive supports up to 512 titles and 64 groups. Custom launchers may display a different order.

<p align="center"><img src="assets/license.png" width="800" alt="License"></p>

[GNU GPLv3](LICENSE) (GPL-3.0-only). You can use, modify and share the software, including commercially. Distributed modified versions must also provide their source under the GPL.

Earlier releases retain the license they shipped with.

Copyright (c) 2026 RecentSort contributors.

<details>
<summary align="center"><img src="assets/technical-details.png" width="800" alt="Technical Details"></summary>

Set `fast_return=0` in `RecentSort.ini` to check the whole library every time you leave a game. With the default setting, restart the XMB to pick up other library changes. Folder sorting is optional.

The faster return was tested on a PSP-2000 before it became the default in RC6. RC6 has passed software tests and still needs testing on the console.

Hold **R** during startup to skip sorting for one boot. The [guide](GUIDE.md) explains how to restore timestamps and check the log before removing the plugin.

[Build and test from source](BUILD.md)

</details>

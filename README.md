<!--
  SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# Wrangler

**See, understand and control all the software on your system.**

Wrangler is a software manager for KDE Plasma on CachyOS and Arch. It puts every app on your computer in one window, whichever way it was installed, and helps you keep it tidy, up to date and under control.

<table>
  <tr>
    <td><a href="docs/screenshots/installed.png"><img src="docs/screenshots/installed.png" alt="Everything installed, in one list" width="400"></a></td>
    <td><a href="docs/screenshots/category.png"><img src="docs/screenshots/category.png" alt="One card per app, with every source" width="400"></a></td>
  </tr>
  <tr>
    <td><a href="docs/screenshots/map.png"><img src="docs/screenshots/map.png" alt="Where the disk space goes, with Games hidden" width="400"></a></td>
    <td><a href="docs/screenshots/sources.png"><img src="docs/screenshots/sources.png" alt="Set up Flatpak, Snap, the AUR and game launchers" width="400"></a></td>
  </tr>
</table>

<sub>Screenshots use demo data, not a real machine's package list or games.</sub>

> **Status: early, pre-release.** Browsing and viewing are well exercised; the parts that change your system are newer. Try it first with `--dry-run`, which only shows what it would do.

## What it does

- **All your app sources in one place.** Arch packages (pacman), Flatpak, Snap, AppImage and, if you choose to turn it on, the AUR. Browse, search, install and remove from any of them, with one card per app showing every way to get it. Missing a source? Wrangler can set it up for you.
- **Your games too.** Games installed through Steam, Lutris and Heroic appear alongside everything else, with their real sizes and ProtonDB ratings for Windows games.
- **One-click updates.** Updates from every source in one list, applied together. A tray icon can tell you when there are updates waiting, and Wrangler lets you know when a restart is needed. When a new package takes over from old ones that pacman would leave behind, the update says so and can remove them in the same step.
- **Keep things tidy.** Find duplicates and leftovers, clear out unused runtimes, old versions and cached downloads, and fix broken shortcuts.
- **Switch an app to another source.** Move an app from, say, a Snap to a Flatpak: the new copy is installed first and the old one is only removed once that works.
- **Keep every app on the source you prefer.** Cleanup's *Preferred sources* tab checks everything installed against the source order you set in Settings and lists the apps that a source you rank higher also has, plus any app left installed twice. Mark each one Replace or Keep, compare the two copies side by side (versions, developer, homepage, sandbox, what would be installed and removed), then switch them all in one go. If a file put there by hand is in the way, Wrangler tells you which one and moves it aside only if you agree.
- **See where your space goes.** A disk map of what is taking up room, by source and category, and sizes throughout.
- **Understand what is installed.** See why something is on your system, what it depends on and what depends on it, as a dependency graph. Before you remove anything, a preview shows exactly what else would go.
- **AppImages made easy.** Add them to your app menu, keep them updated (with rollback), and remove them cleanly.
- **App pages.** Screenshots, descriptions, links and, for Flatpaks, their permissions explained in plain words.
- **KRunner.** Type an app's name into KRunner to open it in Wrangler.

## Designed not to surprise you

Every change is previewed before it happens, using the package managers' own answers rather than guesses, and nothing runs until you confirm. Arch updates are always full system upgrades. AUR packages must be reviewed before they are built, and Wrangler never edits your game launchers' files. More detail is in [docs/DEVELOPING.md](docs/DEVELOPING.md#safety-in-detail).

## Installing

Wrangler is not in any repository yet. From a copy of the source, build and install it as a normal package, so it can be removed cleanly later:

```bash
cd packaging/local
makepkg -si
```

There is also a `wrangler-git` recipe for the AUR; see [packaging/README.md](packaging/README.md).

## Building, contributing and translating

How to build Wrangler, run its tests, and how it is put together are in [docs/DEVELOPING.md](docs/DEVELOPING.md). Translations are welcome; see [po/README.md](po/README.md).

## Licence

Copyright © 2026 Tony Ayre <me@tonyayre.net>

Wrangler is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. See [COPYING](COPYING).

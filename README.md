<!--
  SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# Wrangler

**See, understand and control all the software on your system.**

Wrangler is a KDE Plasma (Kirigami) software manager for CachyOS and Arch. It brings **pacman, Flatpak, Snap, AppImage and the AUR** into one window, along with the games your **Steam, Lutris and Heroic** launchers have installed, and shows how everything on the machine fits together: what is installed, why, what depends on it, how much space it takes, and what would happen if you removed it.

![Everything installed, in one list](docs/screenshots/installed.png)

<p>
  <img src="docs/screenshots/games.png" alt="Steam, Lutris and Heroic games with their sizes" width="32%">
  <img src="docs/screenshots/map.png" alt="Where the disk space goes, with Games hidden" width="32%">
  <img src="docs/screenshots/sources.png" alt="Set up Flatpak, Snap, the AUR and game launchers" width="32%">
</p>
<p>
  <img src="docs/screenshots/browse.png" alt="Browse the catalogue by category" width="32%">
  <img src="docs/screenshots/category.png" alt="One card per app, with every source" width="32%">
</p>

<sub>Screenshots use demo data, not a real machine's package list or games.</sub>

> **Status: early, pre-release.** The read-only parts (inventory, graph, map, search, previews) are the most exercised. The parts that change the system are tested against scratch package roots, fake servers and dry runs, and have not had a long life on real machines yet. Read [Safety](#safety) before using it for real.

## What it does

- **One inventory.** Everything installed, from all sources, with apps separated from the libraries and tools behind them. Search, filter by source and category, sort by size or by how much removing something would free. The chip on each source says how many you would see if you picked it. A **Runtimes and tools** view lists every runtime and base in one place.
- **Games.** What Steam, Lutris and Heroic (native or Flatpak) have installed sits in the same list, with the launcher's own icons and real sizes. The runtimes behind them (Proton, Wine builds, DXVK, the Steam Linux Runtimes) are listed as runtimes, not games. A store that installs games inside its own Wine prefix (Ubisoft Connect, say) is shown at its own small size, with each game it installed listed separately. Wrangler only reads the launchers' files: **Modify** opens the launcher that manages a game, and Wrangler never removes one itself. A game without a Linux version shows its **ProtonDB** rating (Platinum to Borked), which opens its ProtonDB page; one with a Linux version says Native. Other launchers' games are matched to Steam through the umu database Heroic keeps, or by an exact name in your Steam library, and get no rating when the match is not certain. Ratings are asked only for games on screen, kept for a week, and can be switched off.
- **Why is this installed?** The shortest chains from something you chose to the package in question, and orphans across sources (pacman packages, Flatpak runtimes, Snap bases).
- **Dependency graph.** A readable graph for any item, with what it needs and what needs it. Keyboard accessible.
- **Disk map.** A treemap or sunburst of where the space goes, by source and category. Click into a category; the title-bar back arrow takes you back out. **Hide…** leaves any source or category off the map, so one big one (Games, say) does not crowd out the rest.
- **Removal previews.** Drawn as a graph (red is what would go), with "remove only this", "with exclusive dependencies" and "also its configuration".
- **Cleanup.** Orphans, unused Flatpak runtimes and Snap bases, old Snap revisions, the pacman cache, and broken AppImage launchers. A launcher whose folder is missing (an unplugged drive, say) is not called broken, and "Fix all" only touches launchers Wrangler made.
- **Get more sources.** One page that shows which of Flatpak (with Flathub), Snap, the AUR, AppImage support, Steam (including switching on the `multilib` repository it needs), Lutris and Heroic this machine is missing, and sets them up. **Set up** first lists every step, package and command; the task then runs with its output on screen and says plainly how it ended.
- **Switching source.** Installing the same app from another source can replace the old copy: the new one goes in first, the old one is removed only if that worked, and the result of both steps is shown on one page.
- **App pages like Discover's.** Screenshots (click to enlarge), the full description, the developer and the app's links (homepage, documentation, bug tracker, source code, donate...), for installed apps and in the install window. A Flatpak app's permissions are listed in plain words, with broad access (all your files, every device) marked. Screenshots can be switched off in Settings.
- **Browse and search.** One card per app with every way to get it. Explore by category, or search across all sources. Each option shows what an install would add, the download and disk size, and the sandbox situation, computed by the package manager's own resolver.
- **Updates and history.** One combined view. Pacman is always a full system upgrade (no partial upgrades), with a check of the distribution's news first. History merges `pacman.log`, `flatpak history` and Snap changes. An installed AUR package with a newer version can be updated from its review screen. An optional tray icon shows the update count and can start at login. When an update needs a restart (a new kernel, systemd, glibc, a driver), a **Restart needed** notification stays on screen until you restart or close it, with a **Restart now** button.
- **AppImage manager.** Import, put in the application menu, desktop shortcuts, autostart, launch arguments, updates with rollback, and removal with a related-settings review. Choose where your AppImages live, and Wrangler offers to move the existing ones. Two AppImages with the same name each keep their own launchers, icons and settings.
- **AUR (optional, off by default).** Search, package info, the recipe shown for review (the PKGBUILD, its install scripts and the files it uses from the package's repository, with a diff since you last read it and flagged risky patterns), then the build runs through `paru` or `yay` in an embedded Konsole.
- **KRunner.** Type an app's name in KRunner and open its install options in Wrangler.
- **App icons** from each source, including AppImageHub's own icons.

Wrangler also tolerates a messy, uncategorised system: it never insists on tidying, and anything uncategorised can be sorted from inside the app.

## Safety

Wrangler is designed around not surprising you:

- **Previews come from the real package manager.** Native plans are libalpm's own resolution, Flatpak plans come from the transaction's operation list, and Snap plans come from snapd. Nothing is guessed.
- **The root helper re-checks.** Changes to pacman go through a small KAuth/polkit helper, which recomputes the plan and refuses to proceed if it differs from what you approved, or if there is no approved list at all. It reads `pacman.conf` through `pacman-conf`, so `Include=` files, mirrors, signature levels and `HoldPkg` are honoured exactly as pacman honours them.
- **No partial upgrades.** Installing from pacman always means a full system upgrade in the same transaction.
- **AUR is review-first.** It is opt-in, you must tick that you have read the recipe, and the build runs as you in a terminal, never as root. Wrangler never runs `makepkg` or the helper behind your back. It does not trust `.SRCINFO` alone (an install script the PKGBUILD names but `.SRCINFO` hides is shown and flagged), and just before the terminal opens it fetches every reviewed file again: if anything changed, nothing is built. `paru`/`yay` still clone the recipe themselves a moment later and show their own review.
- **Community AppImages are unverified and never run by Wrangler.** The AppImageHub catalogue is opt-in and says so. Reading an AppImage's metadata never executes it.
- **Downloads are checked before they replace anything.** AppImage updates and catalogue installs must arrive whole, at the size the release states, and match the checksum it publishes where there is one (GitHub's SHA-256 asset digest, or the SHA-1 in a `.zsync` file). Otherwise the installed version is left alone.
- **Cancel means what it says.** Flatpak, Snap and download jobs stop when cancelled (snapd undoes what it can). A pacman change that is already running as root cannot be stopped safely, so Wrangler says so and reports how it really ended. An AUR build is stopped by closing its terminal.
- **Game launchers are read-only.** Wrangler reads Steam's, Lutris's and Heroic's own files and never edits them or removes a game; Modify only opens the launcher.
- **Setup actions are fixed.** The helper can also switch snapd on and uncomment `[multilib]` in `/etc/pacman.conf` (keeping a copy as `pacman.conf.wrangler-bak`). Both do exactly that and take no arguments, and each is shown in the preview before you confirm it.
- **Dry run.** `--dry-run` makes every removal, install and cleanup only record the commands it would run.
- **Sandbox.** `--sandbox DIR` keeps everything Wrangler writes (library, launchers, icons, settings, caches) under `DIR`, so you can try it without touching your home folder.

Network use is limited and visible: the Snap store and AUR are only asked about your search words (and only when enabled), AppImageHub icons load from `appimage.github.io` as cards appear, and nothing is contacted for AppImages until you press a button.

## Installing

Wrangler is not in any repository yet. From a checkout of the source (no download needed), build and install it as a normal pacman package, so it can be removed cleanly:

```bash
cd packaging/local
makepkg -si
```

This builds the tree you are standing in. To track GitHub instead, `packaging/PKGBUILD` (`wrangler-git`) is the one for the AUR; see [packaging/README.md](packaging/README.md).

## Building from source

Needs Qt 6, KDE Frameworks 6, and these libraries: libalpm, libflatpak, AppStream (Qt), Graphviz (`libgvc`), libyaml. At run time it expects `unsquashfs` (squashfs-tools) for AppImage metadata.

```bash
sudo pacman -S --needed base-devel cmake extra-cmake-modules qt6-base qt6-declarative qt6-tools \
    kirigami kirigami-addons ki18n kcoreaddons kcrash kparts kauth knotifications kstatusnotifieritem \
    krunner qqc2-desktop-style breeze-icons pacman flatpak appstream-qt squashfs-tools libyaml graphviz polkit gettext

cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
```

Optional at run time: `konsole` (AUR builds inside the window), `paru` or `yay`, `flatpak-kcm` (the "Permissions…" button), `firejail`, `appimageupdatetool`, `snapd`, and whichever of `steam`, `lutris` and `heroic` you use. The KRunner plugin is built only if KF6 Runner is found.

### Running without touching your system

```bash
build/bin/wrangler --dry-run --sandbox /tmp/wrangler-sandbox
```

Useful options:

| Option | Meaning |
|---|---|
| `--dry-run` | Never change the system; only log what would be run |
| `--sandbox DIR` | Keep everything Wrangler writes under `DIR` |
| `--fake` | Use fixture data instead of the real package managers |
| `--page PAGE` | Start on a page, for example `map`, `games`, `runtimes`, `sources`, `category:games`, `detail:krita` |
| `--search TEXT` | Search the catalogue, print the matches and exit |
| `--screenshot FILE` | Save a screenshot of the window after loading, then exit |
| `--window-size WxH` | Open the window at this size, e.g. `1280x800` (handy with `--screenshot`) |
| `--tray` | Run with the update counter in the tray and no window |
| `--no-snap-store` | Do not ask the Snap store about search terms |

The KAuth helper and polkit policy are only needed to actually change pacman; a development build never installs them, so removals and installs run in dry-run mode unless you install the package.

## Tests

```bash
QT_QPA_PLATFORM=offscreen ctest --test-dir build --output-on-failure
```

The suite (40 test programs) uses real libalpm transactions against scratch roots built with `repo-add`, fake snapd and HTTP servers, real squashfs AppImages built on the fly, and a static audit of the QML for missing icons, unnamed controls and untranslatable strings. Nothing in it touches your installed packages.

## How it is put together

- `src/core`: the logic, with no QML: backends, the dependency graph and its footprint maths, the catalogue (SQLite FTS5), planners, jobs, the AppImage manager, the AUR review code.
- `src/helper`: the root-run KAuth helper and its polkit actions.
- `src/app`: the Kirigami application and the QML pages.
- `src/krunner`: the KRunner plugin.

The design and the build plan are in [docs/DESIGN.md](docs/DESIGN.md) and [docs/PLAN.md](docs/PLAN.md).

## Translating

Wrangler uses KDE's KI18n. `po/wrangler.pot` is the template and `po/extract-messages.sh` regenerates it. To add a language, copy the template to `po/<lang>/wrangler.po` and translate it. See [po/README.md](po/README.md).

## Licence

Copyright © 2026 Tony Ayre <me@tonyayre.net>

Wrangler is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. See [COPYING](COPYING).

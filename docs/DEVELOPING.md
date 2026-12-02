<!--
  SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# Developing Wrangler

How Wrangler is built, tested and put together. For what it does, see the [README](../README.md).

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

To build and install a pacman package from the checkout instead, see [packaging/README.md](../packaging/README.md).

## Running without touching your system

```bash
build/bin/wrangler --dry-run --sandbox /tmp/wrangler-sandbox
```

| Option | Meaning |
|---|---|
| `--dry-run` | Never change the system; only log what would be run |
| `--sandbox DIR` | Keep everything Wrangler writes (library, launchers, icons, settings, caches) under `DIR` |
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

The suite uses real libalpm transactions against scratch roots built with `repo-add`, fake snapd and HTTP servers, real squashfs AppImages built on the fly, and a static audit of the QML for missing icons, unnamed controls and untranslatable strings. Nothing in it touches your installed packages.

## How it is put together

- `src/core`: the logic, with no QML: backends, the dependency graph and its footprint maths, the catalogue (SQLite FTS5), planners, jobs, the AppImage manager, the AUR review code.
- `src/helper`: the root-run KAuth helper and its polkit actions.
- `src/app`: the Kirigami application and the QML pages.
- `src/krunner`: the KRunner plugin.

The design and the build plan are in [DESIGN.md](DESIGN.md) and [PLAN.md](PLAN.md).

## Safety in detail

- **Previews come from the real package manager.** Native plans are libalpm's own resolution, Flatpak plans come from the transaction's operation list, and Snap plans come from snapd. Nothing is guessed.
- **The root helper re-checks.** Changes to pacman go through a small KAuth/polkit helper, which recomputes the plan and refuses to proceed if it differs from what you approved, or if there is no approved list at all. It reads `pacman.conf` through `pacman-conf`, so `Include=` files, mirrors, signature levels and `HoldPkg` are honoured exactly as pacman honours them.
- **No partial upgrades.** Installing from pacman always means a full system upgrade in the same transaction, after a check of the distribution's news.
- **AUR is review-first.** It is opt-in, you must tick that you have read the recipe, and the build runs as you in a terminal, never as root. Wrangler never runs `makepkg` or the helper behind your back. It does not trust `.SRCINFO` alone (an install script the PKGBUILD names but `.SRCINFO` hides is shown and flagged), and just before the terminal opens it fetches every reviewed file again: if anything changed, nothing is built. `paru`/`yay` still clone the recipe themselves a moment later and show their own review.
- **Community AppImages are unverified and never run by Wrangler.** The AppImageHub catalogue is opt-in and says so. Reading an AppImage's metadata never executes it.
- **Downloads are checked before they replace anything.** AppImage updates and catalogue installs must arrive whole, at the size the release states, and match the checksum it publishes where there is one (GitHub's SHA-256 asset digest, or the SHA-1 in a `.zsync` file). Otherwise the installed version is left alone.
- **Cancel means what it says.** Flatpak, Snap and download jobs stop when cancelled (snapd undoes what it can). A pacman change that is already running as root cannot be stopped safely, so Wrangler says so and reports how it really ended. An AUR build is stopped by closing its terminal.
- **Game launchers are read-only.** Wrangler reads Steam's, Lutris's and Heroic's own files and never edits them or removes a game; Modify only opens the launcher. Games from other launchers are matched to Steam (for ProtonDB ratings) through the umu database Heroic keeps, or by an exact name in your Steam library, and get no rating when the match is not certain.
- **Setup actions are fixed.** The helper can also switch snapd on and uncomment `[multilib]` in `/etc/pacman.conf` (keeping a copy as `pacman.conf.wrangler-bak`). Both do exactly that and take no arguments, and each is shown in the preview before you confirm it.

Network use is limited and visible: the Snap store and AUR are only asked about your search words (and only when enabled), AppImageHub icons load from `appimage.github.io` as cards appear, ProtonDB is asked only about games on screen (cached for a week, and can be switched off), and nothing is contacted for AppImages until you press a button.

## Translating

Wrangler uses KDE's KI18n. `po/wrangler.pot` is the template and `po/extract-messages.sh` regenerates it. To add a language, copy the template to `po/<lang>/wrangler.po` and translate it. See [po/README.md](../po/README.md).

<!--
  SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# Wrangler — Build Plan

See [DESIGN.md](DESIGN.md) for the architecture. Phases are ordered so that each one produces something useful on its own. **Read-only features come first**, because the app is valuable as an inspector before it ever touches the system.

## Repository layout

```
Wrangler/
├── CMakeLists.txt                # ECM, KF6, Qt6, find libalpm/libflatpak/AppStreamQt/graphviz
├── src/
│   ├── core/                     # libwrangler-core (no QML)
│   │   ├── model/                # Item, Edge, AppEntity, InstallPlan
│   │   ├── graph/                # SystemGraph, Dominators, WhyInstalled, Footprint
│   │   ├── categorise/           # Categoriser + rules loader
│   │   ├── catalog/              # CatalogIndex (SQLite/FTS5), matcher
│   │   ├── jobs/                 # JobQueue, Job
│   │   └── backends/
│   │       ├── alpm/  flatpak/  snap/  appimage/  aur/  fake/
│   ├── helper/                   # wrangler-alpm-helper (KAuth) + polkit policy
│   ├── app/                      # main.cpp, QML-exposed models/controllers
│   │   └── qml/                  # pages/, components/ (GraphView, SourceBadge, SizeBar…)
│   └── graphview/                # QQuickItem edge renderer + layout worker
├── data/
│   ├── categories.yaml           # curated categorisation rules
│   ├── snap-appstream-map.yaml
│   ├── app-aliases.yaml          # curated: ids (or entries) that are the same app
│   ├── app-apart.yaml            # curated: pairs that are never the same app
│   ├── net.tonyayre.wrangler.desktop, metainfo, icons, dolphin servicemenu
├── tests/                        # QtTest units + fixtures (alpm DB snapshot, snapd JSON, appstream)
├── packaging/PKGBUILD
└── docs/
```

## Phase 0: Skeleton (≈1 week)
- [x] CMake/ECM project, Kirigami `ApplicationWindow`, GlobalDrawer with empty pages, KAboutData, i18n setup.
- [x] `Backend` interface, `Item`/`Edge` model, and a **FakeBackend** with fixture data so UI work never waits on real backends.
- [x] Unit test harness (QtTest + CTest), clang-format, clazy, CI (GitHub Actions in an `archlinux`/CachyOS container).
- [x] `PKGBUILD` that builds from git.

**Done when** `wrangler` launches and shows fake items in a list.

## Phase 1: Unified read-only inventory (≈2–3 weeks)
- [x] **AlpmBackend (read)**: local DB, install reason, size, repo, groups, depends/optdepends/provides with satisfier resolution, foreign detection. Reload when `pacman.log` changes.
- [x] **FlatpakBackend (read)**: system and user installations, apps/runtimes/extensions, runtime and extension edges.
- [x] **SnapBackend (read)**: snapd socket client (QLocalSocket + minimal HTTP/1.1), `/v2/snaps`, `/v2/connections`, base/content edges, confinement.
- [x] **AppImageBackend (read)**: scan the configured folders, ELF/squashfs metadata via `unsquashfs`, SHA-256 dedupe.
- [x] **Categoriser v1**: AppStream, desktop files, name/path/group rules, `categories.yaml`, overrides.
- [x] Pages: **Overview** (counts and sizes by source) and **Installed** (Apps only ⇄ Everything, category tree, source chips, search, table and grid).
- [x] Basic **App detail** page: header, metadata, files list.

**Done when** all ~1,987 + 44 + 19 + 8 items on this machine appear in one window, the default view shows roughly 400 "apps", and the AppImage duplicates are flagged.

## Phase 2: Dependency graph and insight (≈3 weeks)
- [x] `SystemGraph` with a virtual ROOT. Lengauer–Tarjan dominators give **exclusive footprint** and **shared counts**.
- [x] **Why installed?** shortest root chains. Generalised **orphans** (pacman, Flatpak runtimes, snap bases).
- [x] Cross-source **duplicate app detection** via AppEntity grouping.
- [x] **GraphView** component: Graphviz layout worker, batched edge renderer, pooled node delegates, expand/collapse, re-centre, fan-out collapsing, list fallback.
- [x] **Dependencies** and **Why installed?** tabs. Sort Installed by exclusive footprint.
- [x] **Map** page: sunburst and treemap.
- [x] Benchmarks: full graph build under 500 ms, dominator rebuild under 50 ms on this machine.

**Done when** clicking any app shows a readable graph, and the footprint numbers match `pacman -Rs` dry runs on 20 sampled packages (automated test).

## Phase 3: AppImage manager (≈2 weeks; user-level only, no root needed)
- [x] Import (drag-drop, picker, "found in ~/Downloads" suggestions), move to the library, `+x`, dedupe.
- [x] Add to menu / remove from menu, desktop shortcut, autostart, custom args/env, `kbuildsycoca6` refresh.
- [x] Dolphin service menu and MIME handler (`net.tonyayre.wrangler.appimage.desktop`).
- [x] Update check (`.upd_info` → appimageupdatetool or GitHub releases), keep the previous version for rollback.
- [x] Removal with a related-config review, and a health check for broken launchers.

**Done when** the 8 AppImages on this machine are consolidated into `~/Applications` with no duplicates, appear in Kickoff with icons, and one can be updated.

## Phase 4: Transactions, removal and cleanup (≈3 weeks)
- [x] **wrangler-alpm-helper** (KAuth): remove, mark explicit/dependency, cache clean. Progress, question and log streaming over D-Bus. Polkit policy. Lock detection.
- [x] Flatpak uninstall via `FlatpakTransaction`. Snap remove via `/v2/snaps` plus change polling.
- [x] **JobQueue** with an Activity page, persistent log, and KNotifications.
- [x] **Removal preview** drawn as a graph (red = will be removed), with options: remove only / with exclusive deps / also config.
- [x] **Cleanup** page: orphans, unused runtimes/bases, old snap revisions, pacman cache, broken launchers.
- [x] Integration tests for the helper: real libalpm transactions against a scratch root (no container needed; see tests/tst_alpmops.cpp).

**Done when** the 6 orphans and any unused Flatpak runtimes can be reviewed and removed from the UI, and the result matches what `pacman -Qdt` / `flatpak uninstall --unused` would do.

## Phase 5: Catalogue, search and install (≈4 weeks)
- [x] **CatalogIndex**: sync DBs + swcatalog, Flathub appstream, snap `/v2/find` with a cache, optional AppImageHub. FTS5 search. Background refresh.
- [x] **Matcher**: AppStream ID, then desktop/launchable, then the snap map and heuristics. Merge/split UI.
- [x] **Browse & Search** page with one card per AppEntity and source badges.
- [x] **Planners**: alpm read-only resolver for previews (helper verifies before commit), the **no-partial-upgrade rule** (combined "update system + install"), Flatpak `ready`-signal op list, snap base/content resolution.
- [x] **Source chooser** (§5.3) with per-source new-deps count, disk delta and sandbox info, and a graph preview with new nodes highlighted.
- [x] Install for all three sources, plus "Download AppImage" from AppImageHub (with an explicit unverified warning).
- [x] "Switch source" flow for apps installed from more than one source.
- [x] Settings: source preference order with per-category overrides.

**Done when** searching "krita" shows one card with three sources, each option's preview is accurate (checked against `pacman -S --print`, the Flatpak transaction op list, and snapd), and installs work end to end.

## Phase 6: Updates and history (≈2 weeks)
- [x] Updates page: combined preview across sources. Pacman is always a full sysupgrade. CachyOS/Arch news check.
- [x] History tab and Activity merge pacman.log, `flatpak history` and snap changes.
- [x] Optional tray/status notifier with the update count.

## Phase 7: Polish and extras (ongoing)
- [x] AUR: search and info via RPC, PKGBUILD review, build through `paru` in an embedded Konsole part.
- [x] KRunner plugin, Flatpak permission override shortcut (link to the Flatpak KCM).
- [x] Accessibility pass, translations (template + tooling), metainfo and screenshots, packaging checked with `makepkg`.
- [ ] HIG review on a real session, actual submission to the AUR / CachyOS repo (needs a real URL; see `packaging/README.md`).

## Phase 8: Release readiness
- [x] Core `tr()` strings go through the same gettext catalogue as `i18n()` (`CoreTranslator`, tested).
- [x] Source chooser no longer shows the page behind it through gaps; dry-run banner readable beside the sidebar.
- [x] Release PKGBUILD from a tagged tarball (`packaging/release/`), built with `makepkg`.
- [x] Own application id: `net.tonyayre.wrangler`.
- [ ] Push to GitHub, tag `v0.1.0`, run on a real session for the HIG review.

## Phase 9: Review fixes
A code review found 25 problems (security, correctness, memory); all are fixed, with tests:
- [x] High: cancelling jobs (KAuth, Flatpak, Snap), worker lifetime on quit, AUR terminal hangs, AUR review not trusting `.SRCINFO` alone and re-checking before the build, verified AppImage downloads, "Fix all" sparing other programs' launchers.
- [x] Medium: unique AppImage ids, escaped launcher values, `+` in AUR queries, complete snapd replies, health fixes by path, slow AppImage calls off the UI thread.
- [x] Low: libalpm and Flatpak leaks, thread-safe PKGBUILD scanner, no install without a confirmed list, cancelled jobs signal their end, trimmed job history, safe AppImage update restore, atomic review store, icon size limit, `HoldPkg` via `pacman-conf`.
- [x] Found on the way: `pacman-conf` values were parsed as `Key = value`, so the root helper got empty mirror URLs, GPGDir and per-repo signature levels.
- [ ] Try the root helper, Konsole terminal and the reworked AppImage screens on a real session.

## Testing strategy
- **Unit tests** against fixtures: recorded snapd JSON responses, a captured alpm local DB from this machine (sanitised), sample AppImages (tiny type-2 test images built in CI), and Flathub appstream excerpts.
- **Graph tests**: dominator/footprint results compared with `pacman -Rsp` and `pactree -r` outputs.
- **Helper integration tests** in a disposable CachyOS container (podman), with a real libalpm against a scratch root.
- **UI**: FakeBackend-driven screenshot tests (`qmltestrunner`), plus a manual test checklist per phase.

## Effort summary
About 4–5 months part-time to reach phase 6 for one developer. Phases 1–3 (about 2 months) already deliver the inspector and AppImage manager, which is most of the day-to-day value, without any root operations.

## Open decisions (sensible defaults chosen)
| Question | Default |
|---|---|
| C++ vs Python (PyQt6 + Kirigami) | C++. Native fit with libalpm/libflatpak/KAuth. Python would be faster to prototype but would need ctypes for alpm. |
| Embed libalpm transactions vs drive `pacman` CLI in the helper | libalpm, for structured progress and questions. A CLI fallback is kept for phase 4 if time is short. |
| Include AUR? | Read-only from phase 1, install in phase 7. |
| Graph layout library | Graphviz `dot`. Revisit OGDF if layouts look poor. |

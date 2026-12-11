<!--
  SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# Wrangler — Design

> One place to see, understand and control every piece of software on a CachyOS / KDE Plasma machine — native packages, Flatpaks, Snaps and AppImages — with dependencies shown as pictures, not walls of text.

## 1. The problem, measured on this machine

| Source | What's there | What the user actually chose |
|---|---|---|
| pacman (CachyOS + Arch repos) | 1,987 packages | 369 explicitly installed; 1,618 pulled in as dependencies; 6 orphans; 10 foreign (AUR) |
| Flatpak (Flathub, system) | 44 refs | 24 apps riding on 20 runtimes |
| Snap | 19 snaps | some are apps, the rest are bases and content snaps |
| AppImage | 8 files | 2 are duplicates (`curseforge`, `GitHub-Copilot` exist in both `~/Downloads` and `~/Applications`), none is in the app menu |

Existing tools show one of two views. Discover/Pamac/GNOME Software show an app store with icons, and the 1,618 dependencies disappear. `pacman -Q`, `flatpak list` and `snap list` show raw text with no idea which entries are apps and which are plumbing. None of them works across all four sources, and none can answer:

- *Why is this package installed?*
- *What would I really get back if I removed this app?*
- *What will installing this drag in, and is the Flatpak or the native build lighter?*
- *Do I have the same app installed twice from different sources?*

## 2. Design principles

1. **Apps first, plumbing on demand.** The default view shows the ~400 things a person chose. Everything else hangs off those as dependencies and stays one click away.
2. **Every number can be explained.** Every size, count and dependency comes with a "show me why".
3. **Sources are equal citizens.** A Flatpak runtime and a pacman library are both "dependencies". The UI uses the same words and the same visual language for both, with a coloured source badge.
4. **Never surprise.** Every change shows a full preview: what gets added, removed or upgraded, and the size, across every source, before anything runs.
5. **Respect the platform.** Use the native tools' semantics: no partial upgrades on Arch, Flatpak/snapd polkit flows, XDG paths. Don't reinvent the package managers. Orchestrate them.
6. **Native KDE.** Kirigami and Breeze, KDE notifications, Dolphin integration. It should feel like part of Plasma 6.

## 3. Technology choices

| Concern | Choice | Why |
|---|---|---|
| Language | **C++20** | libalpm and libflatpak are C libraries; this is KDE's first-class path. |
| UI | **Qt 6.12 + Kirigami 6 + kirigami-addons (QML)** | Native Plasma look, adaptive layouts, already installed. |
| Frameworks | ECM, KCoreAddons, KI18n, KConfig, KNotifications, KIO, KAuth, KCrash, KDBusAddons, KStatusNotifierItem | Standard KF6 building blocks. |
| Native packages | **libalpm** (read in-process) + **KAuth/polkit helper** (writes) | Fast, accurate reads with no shelling out. Root only where it's needed. |
| Flatpak | **libflatpak** | Installed refs, remotes, appstream, `FlatpakTransaction` with a pre-commit operation list. |
| Snap | **snapd REST API** over `/run/snapd.socket` | The official API. snapd runs its own polkit auth (`X-Allow-Interaction`). |
| AppImage | **Own module** + `unsquashfs` (squashfs-tools) for metadata | No central manager exists, so we build one. See §6.4. |
| App metadata | **AppStreamQt** (`/usr/share/swcatalog`, Flathub appstream) | Names, icons, categories, screenshots, component IDs for cross-source matching. |
| Graph layout | **Graphviz (libgvc/cgraph, `dot`)**, computed off the UI thread | Proven layered layout. We only take the coordinates; rendering is ours. |
| Local index | **SQLite + FTS5** via QtSql in `~/.cache/wrangler/` | Instant search across ~15k repo packages, ~3k Flathub apps and cached snap results. |
| Build/package | CMake + ECM, PKGBUILD for CachyOS | |

**Why not a Discover plugin?** Discover's backend model (`AbstractResourcesBackend`) is store-first. It has no concept of a dependency graph, exclusive footprint or cross-source equivalence, and CachyOS ships no PackageKit. Wrangler is a separate app, but it reuses the same AppStream data so app identities match what Discover shows.

## 4. Architecture

```
┌──────────────────────────── wrangler (GUI, user) ─────────────────────────────┐
│  QML / Kirigami pages                                                         │
│      ▲  models (QAbstractItemModel / QML_ELEMENT)                             │
│  ┌───┴──────────────────────────── libwrangler-core ───────────────────────┐  │
│  │ Inventory   CatalogIndex   GraphEngine   Categoriser   PlanBuilder      │  │
│  │      ▲            ▲             ▲              ▲             ▲          │  │
│  │      └──────── Backend interface (one per source) ───────────┘          │  │
│  │   AlpmBackend │ FlatpakBackend │ SnapBackend │ AppImageBackend │ (Aur)  │  │
│  │                         JobQueue / TransactionManager                   │  │
│  └─────────┬──────────────────┬─────────────────┬──────────────────────────┘  │
└────────────┼──────────────────┼─────────────────┼─────────────────────────────┘
             │ D-Bus (KAuth)    │ libflatpak      │ HTTP over unix socket
   ┌─────────▼──────────┐  ┌────▼──────────────┐ ┌▼──────────────┐
   │ wrangler-alpm-     │  │ flatpak-system-   │ │ snapd         │
   │ helper (root,      │  │ helper (polkit)   │ │ (polkit)      │
   │ polkit-gated)      │  └───────────────────┘ └───────────────┘
   └────────────────────┘
```

### 4.1 Backend interface

```cpp
class Backend : public QObject {
public:
    virtual Source source() const = 0;                       // Native, Aur, Flatpak, Snap, AppImage
    virtual QFuture<Inventory> loadInstalled() = 0;          // nodes + edges for what's installed
    virtual QFuture<QList<CatalogEntry>> loadCatalog() = 0;  // what's available (for the index)
    virtual QFuture<InstallPlan> planInstall(const QList<ItemRef>&) = 0;
    virtual QFuture<InstallPlan> planRemove(const QList<ItemRef>&, RemoveMode) = 0;
    virtual QFuture<InstallPlan> planUpdate(const QList<ItemRef>& = {}) = 0;
    virtual Job* execute(const InstallPlan&) = 0;            // progress, log, cancel, result
};
```

Every backend produces the same graph vocabulary. The rest of the app never knows where an item came from, apart from showing its badge.

### 4.2 Unified data model

```
Item     { ref(source,id), name, version, summary, installedSize, downloadSize,
           kind, explicit, installReason, category, appstreamId?, icon?, origin(repo/remote/channel/path) }
Edge     { from, to, type }   type ∈ depends | optdepends | makedepends(AUR) |
                                    flatpak-runtime | flatpak-extension | snap-base | snap-content | provides
AppEntity{ appstreamId | heuristicKey, members: [Item…] }   // "Krita" spanning native + flatpak + snap
```

`kind` is one of: **Application, CLI tool, Runtime, Library, Font, Driver/Firmware, Kernel/Boot, Desktop component, Dev tool, Language module (python-/perl-/rust-…), Theme/Icons, Meta/Group, Data**.

### 4.3 Graph engine: the core idea

All installed items from all sources go into one directed graph. A virtual **ROOT** node points at every *explicitly installed* item: pacman `Explicit` reason, Flatpak apps (not runtimes), snaps of type `app`, every AppImage.

- **Provider resolution.** pacman deps are often virtual (`sh`, `libGL.so=1-64`). Resolve them to the installed provider with `alpm_find_satisfier`, and keep the virtual name as the edge label.
- **Dominator tree (Lengauer–Tarjan) from ROOT.** For each app X, the nodes X dominates are exactly the dependencies that **only X needs**. This gives three numbers per app:
  - **Own size**: the item itself.
  - **Exclusive footprint**: own size plus the dominated nodes. *"Removing this frees 1.2 GB and 37 packages."*
  - **Shared**: reachable from X but also needed by others. *"Uses 212 shared packages (also used by 41 other apps)."*
- **Why installed?** Reverse search from a node to the explicit roots. Show the shortest chains: *`libva` ← `mesa` ← `plasma-desktop` (you installed this)*.
- **Orphans** have no path from ROOT (pacman `-Qdt` generalised). This covers unused Flatpak runtimes and unused snap bases too.
- **Optional deps** are drawn as dashed edges and don't count toward reachability. Note an installed optdep that nothing hard-requires: it's *"kept alive only because you installed it as a dependency"*.
- **Duplicates across sources**: an `AppEntity` with more than one installed member gets a warning badge. Example: Firefox is installed both as a pacman package and as a Snap.

Recompute incrementally after each transaction. The full graph is about 2.1k nodes and 15k edges, so a dominator rebuild takes milliseconds.

### 4.4 Categoriser

Rules run in order, and the first confident match wins. Every result shows how it was decided ("from AppStream", "rule: lib32-*").

1. **User override.** Stored in `~/.config/wrangler/settings.ini`. Always wins.
2. **AppStream component** (archlinux-appstream-data, Flathub appstream, snap store `categories`): component type gives the kind, freedesktop `Categories` give the category.
3. **Installed `.desktop` files** owned by the package (alpm file list): `Categories=`, plus `Terminal=true` means a CLI app.
4. **Packaging signals**: pacman groups (`plasma`, `kf6`, `xorg`, `cachyos`…), name patterns (`lib*`, `lib32-*`, `python-*`, `ttf-*`/`otf-*`, `*-firmware`, `linux-cachyos*`, `*-dkms`, `*-headers`), file paths (`/usr/lib/*.so` only means Library; `/usr/share/fonts` means Font; `/usr/lib/modules` means Kernel; only `/usr/bin` means CLI tool).
5. **Shipped rule file** `categories.yaml`. Curated, community-editable, versioned with the app.
6. Fallback: **Uncategorised**, collected on one page so the user can sort them quickly.

Top-level taxonomy shown in the UI:

- **Apps**: Internet, Office, Graphics, Multimedia, Games, Development, Education, Science, Utilities, System Tools, Settings
- **System**: Kernel & Boot, Drivers & Firmware, Desktop (Plasma/KDE), Display & Audio stack, Networking, Fonts, Themes
- **Building blocks**: Libraries, Language runtimes & modules, Flatpak runtimes, Snap bases, Dev toolchains

### 4.5 Catalog index and cross-source matching

`CatalogIndex` is an SQLite table built from:

- pacman **sync DBs**: all `cachyos*`, `core`, `extra`, `multilib` packages, joined with `/usr/share/swcatalog/xml/*.xml.gz` for app metadata.
- **Flathub appstream** (libflatpak `flatpak_remote_get_appstream_dir`), refreshed with `flatpak update --appstream`.
- **Snap store** via `GET /v2/find?q=…`. Online only, so results are cached per query. Section browsing uses `/v2/sections`.
- **AppImage**: optional AppImageHub feed (`appimage.github.io/feed.json`). Off by default and labelled "community catalogue, unverified".
- **AUR** (phase 7, optional): the AUR RPC `info`/`search` endpoints.

**Matching**, from strongest to weakest:
1. AppStream ID equality: the Arch appstream data links a component ID to a pkgname, and Flathub uses IDs natively. Ids are first put through the curated `data/app-aliases.yaml`, for apps whose sources state different ids (Arch's `discord` and Flathub's `com.discordapp.Discord`); an alias may also name an entry with no id of its own (`native:<package>`).
2. `.desktop` file name or `<launchable>` equality.
3. Snap: a curated `snap-name → appstream-id` map, or the snap's own common-ids.
4. The same normalised name and the same homepage, even when the AppStream ids disagree. Homepages are compared without scheme, `www.`, trailing slash, query or fragment; a bare code host or umbrella site (`github.com`, `kde.org`) never counts.
5. The same normalised name, when the two groups state no AppStream ids that disagree.

Matches by 4 and 5 show "probably the same app". Pairs on the curated `data/app-apart.yaml` are never put on one card by any of these. The user overrules all of it: "… is not the same app…" on a card's menu or the flag beside a source in *Where to get it* splits an entry out, and "This is the same app as another result…" merges two cards, on this computer at once. The same dialog offers to report it: it opens a GitHub issue in the browser from the `app-match` issue form, filled in with each entry's source, package, version, AppStream id, desktop file and homepage, Wrangler's version, and the line for the curated list that would fix it. Nothing is sent until the user submits it.

Search results show **one card per AppEntity**, with a badge for each available source.

**Nothing waits on the UI thread.** Only worker threads open the index: another thread may be writing to it (ratings arriving, a snap answer being cached), and SQLite then makes readers wait. The UI keeps a status snapshot (ready, count, build date, category counts) that a worker refreshes after every rebuild, and pages show "Reading the catalogue…" or "Updating the catalogue…" until it arrives. Rebuild preparation (the ratings and AppImageHub caches, the Steam library), the staleness check, the inventory's graph, the Sources page's probes and container previews run on workers too. Browse makes only the result cards on or near the screen.

### 4.6 Transactions and the privileged helper

- **pacman (`wrangler-alpm-helper`, KAuth/polkit)**
  - Actions: `net.tonyayre.wrangler.alpm.{install,remove,upgrade,refresh,cleancache}`. Default polkit rule is `auth_admin_keep`.
  - Uses libalpm transactions directly (`alpm_trans_init/prepare/commit`) and streams progress, questions (provider choice, conflicts, key import) and hook output back over D-Bus. Pacman hooks still run because libalpm runs them.
  - **No partial upgrades, ever.** Installing a repo package requires the system to be in sync with the sync DBs Wrangler refreshes. If the refreshed DBs are newer than the installed system, the plan becomes **"Update system + install X"**, shown as one combined preview. That's the Arch-safe behaviour pacman users expect.
  - Respects `/etc/pacman.conf` (CachyOS v3 repos, IgnorePkg, HoldPkg) by reading it through `pacman-conf`, which applies pacman's own parsing (`Include=`, mirrorlists, SigLevel inheritance). `pacman-conf` prints bare values when asked for one directive, and `Key = value` with `--verbose`; both are accepted. `HoldPkg` is also read straight from the file, so a failing `pacman-conf` can only add protection. It never writes the config.
  - The helper refuses an install or upgrade without the list of package names the user confirmed, and stops if the recomputed plan differs from it.
  - The helper takes the alpm lock. If `pacman`/`paru` is already running, the UI says so and waits instead of failing.
- **Flatpak**: a `FlatpakTransaction` with the `ready` signal gives the exact operation list (runtimes and extensions to add) *before* commit. That list becomes the preview. Commit only after the user confirms. System installs use flatpak's own polkit helper.
- **Snap**: `POST /v2/snaps/{name}` with `X-Allow-Interaction: true`. Progress comes from polling `/v2/changes/{id}`. Plans include the base snap and default content providers from `snap info` data.
- **AppImage**: runs as the user and never needs root.

**JobQueue** serialises jobs per source, allows parallel jobs across sources, and keeps a persistent log. Results go to KNotifications.

**Preview contract.** Every `InstallPlan` lists `{toInstall, toUpgrade, toRemove, downloadBytes, installDeltaBytes, warnings}`. The UI draws it as a graph with **new** nodes highlighted. See §5.3.

## 5. User interface

A Kirigami `ApplicationWindow` with a sidebar (GlobalDrawer, collapsible to icons) and stacked pages. Source colours are consistent everywhere: **Native = CachyOS teal**, **AUR = amber**, **Flatpak = blue**, **Snap = orange**, **AppImage = purple**.

### 5.1 Pages

1. **Overview**
   - Stacked bar of disk usage by source, and a donut of *apps vs plumbing*.
   - Cards with actions: "6 orphans (142 MB) → Review", "2 duplicate AppImages", "Firefox installed twice (native + snap)", "3 unused Flatpak runtimes", "Updates: 41 native, 5 flatpak".
2. **Installed**
   - Left: the category tree with counts. Top: source filter chips, a search field, and a toggle **Apps only ⇄ Everything**.
   - Grid of app cards or a dense table (name, source badge, version, own size, exclusive footprint, category, install date).
   - Sort by **exclusive footprint** to find what's really eating space.
3. **App detail** (installed or available)
   - Header: icon, name, summary, source badges (switchable when installed from more than one source), and Launch / Remove / Add to menu actions.
   - Tabs:
     - **Overview**
     - **Dependencies** (graph, §5.2)
     - **Why installed?** (chains to roots)
     - **Files** (KIO-backed tree; "Open in Dolphin")
     - **Permissions** (Flatpak `finish-args` / Snap plugs and confinement / "unsandboxed" for native and AppImage)
     - **History** (pacman.log, `flatpak history`, `/v2/changes`)
4. **Map**: a whole-system view.
   - **Sunburst**: category → app → exclusive dependencies, sized by disk. Click to zoom.
   - Alternative **treemap** mode. Shared dependencies are collected into a "Shared by many" segment so the picture stays honest.
5. **Browse & Search**: a unified catalogue. Category tiles, Featured (from AppStream), and search with source filters. One card per app with a badge per source.
6. **AppImages** (§6.4)
7. **Cleanup**, in two tabs. *Free up space*: orphans, unused runtimes and bases, old snap revisions (`refresh.retain`), the pacman cache (`paccache`-style keep-N), duplicate AppImages, stray `.desktop` entries pointing at missing files. Each line explains why it's safe and has its own preview. *Preferred sources*: every installed app that some source the user ranks higher (Settings, including per-category orders) also has, or whose own source is switched off. Each is marked Replace or Keep; a guessed (name-only) match, an older version, a classic snap or an AppImageHub download starts as Keep, and a Keep is remembered per app and target source. The ones marked Replace are planned together (the native ones as one pacman transaction, so no plan goes stale), reviewed, then run as one task: every new copy goes in before its old one is removed, an install that fails keeps its old copy, and one removal that fails does not stop the rest. AUR targets are never offered, since they need their recipe read first. An app installed twice, with the preferred copy already in, is listed too; Replace then only removes the old copy (an AppImage goes as the AppImages page removes one). The review leaves out, and says why, any app whose old copy cannot be removed. Files that no package owns but a new package would write over (found from pacman's file lists when they are there, otherwise by pacman during the switch) are listed for each app, and that app is left out unless the user ticks "set these files aside": the helper then moves only the files pacman itself reports in the way, and no package owns, to `/var/lib/wrangler/set-aside/<time>/`, never overwriting them and putting them back if the install fails. If the native apps cannot go in together, each is tried on its own within the reviewed plan, so one clash does not hold back the rest. Clicking an app opens a comparison of the two copies: why they were matched (the same AppStream id, the same launcher, or only the name), then name, ids, developer, homepage, summary, licence, version, origin, sandbox and size side by side with each pair marked as agreeing or not, both descriptions, the package manager's plan for installing the new copy and what removing the old one takes with it. Facts come from the catalogue, pacman's package URL and snapd's local record of an installed snap; the Snap store is asked about a snap that is not installed only when the user allows it.
8. **Updates**: grouped by source, with "Update all" producing a single combined preview. Pacman updates are always a full `-Syu` set. When a new package takes over from installed ones that pacman would leave in place (it provides or replaces them, or conflicts with them, by name, but a version bound in its rule misses the installed rebuild, as with geocode-glib and geocode-glib-2), the preview names them and, with the user's tick, removes them in the same transaction; the planner offers them only if removing them resolves, never a package the user chose just because something provides its name, and the helper checks each one again as root. A CachyOS news check warns before big updates (parsed from the CachyOS news feed / `arch-announce`).
9. **Activity**: the job queue with live logs, plus history (the last 200 jobs; the log file is trimmed to match).
   - **Cancelling.** Flatpak transactions are cancelled through a `GCancellable`, Snap changes through snapd's `abort`, and downloads by aborting the request. A libalpm transaction already running in the root helper has no safe stopping point, so its job keeps waiting for the real result and says so. An AUR build is stopped by closing its terminal. Background work that refers to a job or controller is waited for before that object is destroyed (`PendingWork`), so quitting mid-job cannot crash.

### 5.2 Dependency graph view

- **Ego graph.** The selected item sits in the centre, laid out left to right with Graphviz `dot`. Default depth is 2. Clicking a node expands it and double-clicking re-centres on it.
- **Node visuals.** A rounded card shows icon, name and size. The left stripe is the source colour. Fill shows the relationship:
  - solid = exclusive to this app
  - outline = shared, with a "×41" badge for how many other apps use it
  - dashed = optional dependency
- **Collapsing.** Large fan-outs (more than 15 children) collapse into "+212 shared libraries", which expands into a searchable list. Layers can be grouped by category.
- **Cross-source edges.** A Flatpak app → `org.kde.Platform//6.9` → `org.freedesktop.Platform.GL.default` look the same as native deps, just with blue stripes.
- **Side panel.** Totals ("Removing frees: 37 items, 1.2 GB"), legend, and a filter (hide libraries / show only exclusive).
- **List fallback.** An accessible list for keyboard and screen-reader users, with the same data.
- **Rendering.** Edges are drawn by one custom `QQuickItem` (QSGGeometry, batched). Nodes are pooled QML delegates. Layout runs in a worker thread.

### 5.3 Install flow with a source chooser

```
┌ Krita ───────────────────────────────────────────────────────────────────────┐
│  Install from:                                                               │
│  ◉ CachyOS (native, x86-64-v3)   5.2.9   ↓ 112 MB   +14 new deps  (+380 MB)  │
│  ○ Flathub   ✔ verified          5.2.9   ↓ 190 MB   +1 runtime    (shared w/ │
│                                                     6 of your apps) sandboxed│
│  ○ Snap      KDE ✔               5.2.6   ↓ 260 MB   +kf6-core22 content snap │
│                                                                              │
│  [ Dependency preview ]  ● new (green)  ○ already installed  ⚠ conflict     │
│        krita ── qt6-multimedia ● ── gst-plugins-base ○                        │
│              ── kseexpr ●       ── …                                          │
│                                                                              │
│  Total: download 112 MB · disk +380 MB · 15 packages     [ Install ]         │
└──────────────────────────────────────────────────────────────────────────────┘
```

- Each option shows version, freshness, download size, **new** dependency count and disk delta (computed by the backend planner), sandboxing, and verification/publisher.
- The default is the **source preference order** from Settings: CachyOS repo > Flathub > Snap > AppImage. It can be overridden per category ("prefer Flatpak for proprietary/Games").
- If the app is already installed from another source, the chooser offers **"Switch source"**: install the new one, migrate nothing automatically, and offer to remove the old one afterwards along with its exclusive deps.

## 6. Source-specific details

### 6.1 Native (pacman / CachyOS)
- Read with libalpm through a read-only handle on `/var/lib/pacman`, re-opened when `pacman.log` changes (watched with QFileSystemWatcher, which also catches terminal pacman/paru use).
- Show CachyOS-specific signals: the repo tier (`cachyos-v3`, `cachyos-core-v3`…) and when an optimised build is installed versus a generic one.
- Install reason toggling (`--asexplicit` / `--asdeps`) is a first-class action: "I don't care about this one, treat it as a dependency".

### 6.2 Flatpak
- System and user installations both, with per-installation badges.
- Runtimes and extensions are graph nodes. "Unused runtimes" come from the dominator analysis, not just `flatpak uninstall --unused`.
- The permissions tab can open an override editor later (deferred; KDE's Flatpak KCM already exists, so link to it).
- App pages show what an installed app may do in plain words, grouped like Discover's list (network, files, devices, display, sound, other programs), from `flatpak info --show-permissions`, so overrides count. Broad access (all files read-write, every device, the whole session bus, running commands outside the sandbox) is marked. The install window shows the same for an app not yet installed, from the metadata the install transaction already fetched.

### Games and ProtonDB
- Each game records how it runs here: `linux` (a native build), `windows` (through Wine or Proton) or unknown. Steam: the `oslist` in `appcache/appinfo.vdf`, unless `config.vdf`'s `CompatToolMapping` forces a compatibility tool for it. Heroic: the `platform` in its stores' `installed.json` (Amazon sells Windows builds only). Lutris: the runner (`linux`, `wine`, `proton`) and the `platform` column. Bottles: always Windows.
- A Steam app id is only attached when it is certain: the Steam game itself; for Heroic, `store_cache/umu.json` (Heroic's copy of the umu database maps `<runner>_<app name>` to `umu-<Steam app id>`); otherwise one exact name match (case, spaces and punctuation aside) among the games this machine's Steam lists. Two Steam games with the name means no match.
- Games that are not native get a ProtonDB badge: `https://www.protondb.com/api/v1/reports/summaries/<appid>.json` (tier, trending tier, reports; 404 means no reports), asked one at a time for games on screen, without cookies, kept a week in `~/.cache/wrangler/protondb.json`. The badge opens `https://www.protondb.com/app/<appid>`. Settings can switch it off; then nothing is asked.

### App pages (native and Flatpak)
- Like Discover: screenshots (a gallery; click one to enlarge it), the long description, the developer and the links AppStream gives (homepage, documentation, FAQ, bug tracker, contact, source code, get involved, translate, donate).
- All of it is stored in the catalogue index when it is built (table `app_details`, one row per app for the distribution's data and one for Flathub's), so a page reads it on a worker thread without loading AppStream again. The description markup is reduced to paragraphs, lists, emphasis and code, with everything else escaped.
- Screenshot images are the only thing fetched, from the addresses in the data, when a page that shows them is open; they are kept in `~/.cache/wrangler/screenshots`. Settings can switch them off.

### 6.3 Snap
- `GET /v2/snaps` lists installed snaps. `type` (app/base/core/snapd/gadget/kernel) gives the kind, and `base` plus content plugs (`/v2/connections`) give the edges.
- Show confinement plainly. On Arch-based systems without AppArmor enabled, strict snaps run with reduced confinement. Wrangler detects this and says so instead of implying a sandbox exists.
- Revisions: show held and disabled revisions in Cleanup.

### 6.4 AppImage manager
AppImages get a proper lifecycle.

- **Library location**: `~/Applications` (configurable). **Import** by drag-and-drop, file picker, a Dolphin service menu ("Manage with Wrangler"), or scanning `~/Downloads` and similar folders for strays. Import moves or copies the file, sets `+x`, and deduplicates by SHA-256 *and* by embedded app identity.
- **Metadata without executing anything**: parse the ELF header to find the squashfs offset, then `unsquashfs -o <offset>` only the `.desktop`, `.DirIcon`/icon and `usr/share/metainfo/*.xml`. Read the `.upd_info` ELF section for update information and `.sha256_sig`/`.sig_key` for signatures. Type-1 AppImages fall back to a reduced metadata mode.
- **Integration**:
  - **Add to menu** writes `~/.local/share/applications/wrangler-appimage-<id>.desktop` (with `TryExec`, `X-Wrangler-Managed=true`, and the original `Categories`) and installs icons into `~/.local/share/icons/hicolor/...`. It then runs `kbuildsycoca6` so Kickoff sees it immediately.
  - The `<id>` is a slug of the app's name, unique per AppImage: an id already claimed by another AppImage's launchers or settings gets a suffix (`krita`, `krita-2`). Launcher values are escaped for the desktop-entry format: `%` becomes `%%` in `Exec`, paths use `\n`-style escapes, and names taken from inside an AppImage stay on one line, so a file name cannot add keys to a launcher.
  - **Desktop shortcut** copies the launcher to `$(xdg-user-dir DESKTOP)`. Plasma 6 requires the executable bit to trust it, so Wrangler sets that.
  - **Pin to panel / Autostart** (`~/.config/autostart/`), **custom launch arguments**, environment variables, and **"run in Firejail"** if firejail is installed.
- **Updates**: when update info exists (zsync / GitHub releases), check with `appimageupdatetool` if present or a built-in GitHub-releases checker. Keep the previous version until the new one launches successfully, so rollback is one click.
  - A download only replaces anything once it is complete: every write succeeded, the size matches the release (or the `.zsync` header's `Length`), and the checksum matches where one is published (GitHub's `digest`, or the `.zsync` header's `SHA-1`). If moving the new file into place fails, the old one is put back (across file systems too), and the older kept copy is only deleted once the update has worked.
- **"Dependencies"** for AppImages: they're mostly self-contained. The graph shows the host requirements that do exist: `fuse2`/`fuse3` (type-2 runtime), and any libraries the AppImage expects from the host (via an `ldd`-style check on the extracted main binary). A missing one gets a warning.
- **Removal** deletes the file, `.desktop`, icons, desktop shortcut and autostart entry, and offers to remove `~/.config/<app>` with an explicit "these settings folders look related" list. It never deletes them automatically.
- **Health check**: launchers pointing at moved or deleted AppImages, and AppImages not executable. A launcher is only "broken" when its folder exists and the file does not; a missing folder is usually a drive that is not mounted. "Fix all" only touches Wrangler's own launchers; another program's launcher is removed only from its own Fix button, and each fix re-checks the problem by path first.

### 6.5 AUR (optional, phase 7)
- Foreign packages (`pacman -Qm`) are already in the graph from phase 1, badged "AUR / local".
- Installing from the AUR shows the PKGBUILD diff and review screen, then hands off to the user's helper (`paru`, which is detected) in an embedded Konsole part. AUR builds should not run as root, and reviewing PKGBUILDs is part of the safety model. Wrangler doesn't hide that step.
- `.SRCINFO` is the uploader's own summary and nothing checks it against the PKGBUILD, so the review also fetches every `install=` script the PKGBUILD names (a mismatch is a serious finding) and the local source files from the package's repository (patches, scripts; up to 30, binaries shown by hash). Each is scanned and included in the diff.
- Right before the terminal opens, every reviewed file is fetched again and compared; any change stops the build. The helper clones the recipe once more a few seconds later and shows its own review, which covers that last gap.

## 7. Integration with Plasma
- KNotifications for finished jobs and available updates. An optional KStatusNotifierItem shows the update count, a lightweight `wrangler --tray` mode.
- "Restart needed" is a persistent KNotification (no timeout) with a **Restart now** action (`org.kde.LogoutPrompt.promptReboot`, falling back to logind's `Reboot(interactive)`). `RestartMonitor` decides: an update that changed the kernel, systemd, glibc, mesa, a driver or microcode is written to `~/.local/share/wrangler/restart.json` with the boot id, which counts only while `/proc/sys/kernel/random/boot_id` still matches; and whoever installed it, a running kernel whose `/usr/lib/modules/<release>` is gone means a new one replaced it. Closing the notification sets it aside for that boot; a later update that needs a restart shows it again.
- Wrangler's own settings (preferences, manual categories, catalogue matches, the AppImage library and records) are a QSettings INI file, `~/.config/wrangler/settings.ini`. Up to 0.17 they were in `~/.config/wranglerrc`, which is the name KDE Frameworks give the app's KConfig file: KConfig read QSettings' `group\key` lines as escape sequences, and would rewrite them if a framework ever saved there. `SettingsFile::migrate` copies the old file across at start-up when the new one does not exist yet, then takes Wrangler's groups out of the old one (and removes it when nothing else is left).
- The About page is Kirigami Addons' `FormCard.AboutPage`, fed by `KAboutData`; `addAboutComponents` adds the libraries Wrangler links (with the versions they report), the programs it runs and, as credits, the online services it reads.
- Dolphin service menu for `.AppImage`. A MIME handler makes double-clicking an un-imported AppImage offer "Run once / Import & add to menu".
- A KRunner plugin, later: `wr:krita` jumps to the app page.
- Breeze icons for kinds. App icons come from AppStream, the icon theme, or AppImage-extracted icons.
- Follows the KDE HIG, so it adapts to narrow widths. Kirigami already handles this.

## 8. Settings
- Source preference order, with per-category overrides.
- Enabled sources (hide Snap entirely if the user wants).
- AppImage library path and scan folders.
- Refresh policy for the catalogue (on launch / daily / manual) and whether the Snap store or AppImageHub may be queried at all (privacy). Whether app screenshots are downloaded, and whether ProtonDB is asked about Windows games.
- Pacman cache keep count. Confirm before every privileged action, on or off (default on).

## 9. Risks and mitigations

| Risk | Mitigation |
|---|---|
| A bug in a libalpm transaction could damage the system | Read-only libalpm in the GUI. The helper performs a small, well-tested set of operations, with an integration test suite running in a CachyOS container. Dry-run mode logs the equivalent `pacman` command. |
| Partial upgrades | Enforced by the PlanBuilder (§4.6). Covered by unit tests. |
| Snap ↔ AppStream matching is fuzzy | Show confidence, let users merge or split entities, and ship a curated map. |
| Graph too dense to read | Ego graphs, collapsing, category grouping, sunburst for the whole picture. Never draw all 2k nodes at once. |
| Running AppImage code to read metadata | Never executed; read through `unsquashfs` at the ELF-computed offset. |
| pacman/paru running alongside | Lock detection, a log watcher refreshes state, and the UI waits gracefully. |
| Maintaining four backends | A strict Backend interface, fake backends for UI tests, and recorded fixtures (alpm DB snapshots, snapd JSON, Flathub appstream) for unit tests. |

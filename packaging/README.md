<!--
  SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
  SPDX-License-Identifier: GPL-3.0-or-later
-->

# Packaging and submission

`PKGBUILD` builds `wrangler-git` from the repository. Checked so far: the package builds and lists the right files
(binary, KAuth helper and its polkit/D-Bus files, KRunner plugin, desktop files, icon, metainfo, licence) when built
with `makepkg` against a copy of the tree. It has **not** been installed or run from the package.

## Before submitting

1. URLs point at https://github.com/localzuk/Wrangler; the screenshots resolve once `docs/screenshots` is pushed to `main`.
2. **Application id** is `net.tonyayre.wrangler` (desktop files, metainfo, icon, KAuth/polkit action ids, QML module).
3. Tag `v0.1.0`, then in `packaging/release/` run `updpkgsums` and regenerate `.SRCINFO`. That PKGBUILD (`wrangler`, from the tagged tarball) was built with `makepkg` from a local tarball; the checksum is `SKIP` until the tag exists.
4. Regenerate `.SRCINFO` after every PKGBUILD change: `cd packaging && makepkg --printsrcinfo > .SRCINFO`.
5. Run `namcap` on the PKGBUILD and the built package (not installed on the development machine, so not run).

## AUR

```bash
git clone ssh://aur@aur.archlinux.org/wrangler-git.git
cp PKGBUILD .SRCINFO wrangler-git/ && cd wrangler-git
git add PKGBUILD .SRCINFO && git commit -m "Initial import" && git push
```

## CachyOS repositories

CachyOS takes packages through its `CachyOS-PKGBUILDS` repository (merge request with a `wrangler/PKGBUILD`). Their
maintainers expect a tagged release and a stable PKGBUILD, so do the AUR release first.

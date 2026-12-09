// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "helper/AlpmOps.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>

#include <alpm.h>

// A throwaway pacman root owned by the test user, populated with tiny fake packages. Real libalpm
// transactions run against it; the live system is never touched.
struct ScratchRoot {
    QTemporaryDir dir;
    Wrangler::Alpm::Context ctx;
    QStringList log;
    int counter = 0;

    struct Pkg {
        QString name;
        QString version = QStringLiteral("1.0-1");
        QStringList depends;
        QStringList provides;
        bool explicitReason = true;
        QStringList conflicts;
        QStringList replaces;
        QString configContent = QStringLiteral("original\n"); // etc/<name>.conf, listed in backup=
        QStringList extraFiles; // more files it ships, under usr/ ("usr/lib/udev/rules.d/60-x.rules")
    };

    ScratchRoot()
    {
        const QString base = dir.path();
        QDir().mkpath(base + QStringLiteral("/root"));
        QDir().mkpath(base + QStringLiteral("/db/local"));
        QDir().mkpath(base + QStringLiteral("/cache"));
        ctx.root = base + QStringLiteral("/root");
        ctx.dbPath = base + QStringLiteral("/db");
        ctx.logFile = base + QStringLiteral("/pacman.log");
        ctx.cacheDir = base + QStringLiteral("/cache");
        ctx.confFile = base + QStringLiteral("/pacman.conf");
        ctx.log = [this](const QString &l) { log << l; };
        QFile conf(ctx.confFile);
        conf.open(QIODevice::WriteOnly);
        conf.write("[options]\nHoldPkg = pacman glibc\n");
    }

    QString build(const Pkg &p)
    {
        const QString stage = dir.path() + QStringLiteral("/stage%1").arg(++counter);
        QDir().mkpath(stage + QStringLiteral("/usr/bin"));
        QDir().mkpath(stage + QStringLiteral("/etc"));
        QFile bin(stage + QStringLiteral("/usr/bin/") + p.name);
        bin.open(QIODevice::WriteOnly);
        bin.write("#!/bin/sh\n");
        bin.close();
        for (const QString &extra : p.extraFiles) {
            QDir().mkpath(QFileInfo(stage + QLatin1Char('/') + extra).absolutePath());
            QFile x(stage + QLatin1Char('/') + extra);
            x.open(QIODevice::WriteOnly);
            x.write("packaged\n");
        }
        QFile cfg(stage + QStringLiteral("/etc/") + p.name + QStringLiteral(".conf"));
        cfg.open(QIODevice::WriteOnly);
        cfg.write(p.configContent.toUtf8());
        cfg.close();
        QString info = QStringLiteral("pkgname = %1\npkgbase = %1\npkgver = %2\npkgdesc = test package\nurl = "
                                      "\nbuilddate = 1700000000\npackager = test\nsize = 4096\narch = any\n")
                           .arg(p.name, p.version);
        for (const QString &d : p.depends) {
            info += QStringLiteral("depend = %1\n").arg(d);
        }
        for (const QString &d : p.provides) {
            info += QStringLiteral("provides = %1\n").arg(d);
        }
        for (const QString &d : p.conflicts) {
            info += QStringLiteral("conflict = %1\n").arg(d);
        }
        for (const QString &d : p.replaces) {
            info += QStringLiteral("replaces = %1\n").arg(d);
        }
        info += QStringLiteral("backup = etc/%1.conf\n").arg(p.name);
        QFile pi(stage + QStringLiteral("/.PKGINFO"));
        pi.open(QIODevice::WriteOnly);
        pi.write(info.toUtf8());
        pi.close();
        const QString out = dir.path() + QStringLiteral("/%1-%2-any.pkg.tar").arg(p.name, p.version);
        QProcess tar;
        tar.start(QStringLiteral("tar"), {QStringLiteral("-cf"), out, QStringLiteral("-C"), stage,
                                          QStringLiteral(".PKGINFO"), QStringLiteral("usr"), QStringLiteral("etc")});
        tar.waitForFinished(20000);
        return out;
    }

    // Installs the packages with libalpm directly (dependency checks off: the test decides what exists).
    // libalpm records the install reason per transaction, so dependency-reason packages go in their own one.
    bool install(const QList<Pkg> &pkgs)
    {
        QList<Pkg> deps, explicitPkgs;
        for (const Pkg &p : pkgs) {
            (p.explicitReason ? explicitPkgs : deps).append(p);
        }
        return installGroup(deps, ALPM_TRANS_FLAG_ALLDEPS) && installGroup(explicitPkgs, 0);
    }

    bool installGroup(const QList<Pkg> &pkgs, int extraFlags)
    {
        if (pkgs.isEmpty()) {
            return true;
        }
        alpm_errno_t err;
        alpm_handle_t *h = alpm_initialize(ctx.root.toUtf8().constData(), ctx.dbPath.toUtf8().constData(), &err);
        if (!h) {
            return false;
        }
        alpm_option_set_default_siglevel(h, 0);
        alpm_option_set_local_file_siglevel(h, 0);
        bool ok = alpm_trans_init(h, ALPM_TRANS_FLAG_NODEPS | ALPM_TRANS_FLAG_NOSCRIPTLET | extraFlags) == 0;
        for (const Pkg &p : pkgs) {
            if (!ok) {
                break;
            }
            alpm_pkg_t *pkg = nullptr;
            ok = alpm_pkg_load(h, build(p).toUtf8().constData(), 1, 0, &pkg) == 0 && pkg;
            ok = ok && alpm_add_pkg(h, pkg) == 0;
        }
        alpm_list_t *data = nullptr;
        ok = ok && alpm_trans_prepare(h, &data) == 0 && alpm_trans_commit(h, &data) == 0;
        if (!ok) {
            qWarning("scratch install failed: %s", alpm_strerror(alpm_errno(h)));
        }
        alpm_trans_release(h);
        alpm_release(h);
        return ok;
    }

    bool installed(const QString &name)
    {
        alpm_errno_t err;
        alpm_handle_t *h = alpm_initialize(ctx.root.toUtf8().constData(), ctx.dbPath.toUtf8().constData(), &err);
        const bool yes = h && alpm_db_get_pkg(alpm_get_localdb(h), name.toUtf8().constData());
        if (h) {
            alpm_release(h);
        }
        return yes;
    }

    int reason(const QString &name)
    {
        alpm_errno_t err;
        alpm_handle_t *h = alpm_initialize(ctx.root.toUtf8().constData(), ctx.dbPath.toUtf8().constData(), &err);
        alpm_pkg_t *p = h ? alpm_db_get_pkg(alpm_get_localdb(h), name.toUtf8().constData()) : nullptr;
        const int r = p ? int(alpm_pkg_get_reason(p)) : -1;
        if (h) {
            alpm_release(h);
        }
        return r; // 0 explicit, 1 dependency
    }

    // A pacman repository on disk (file://) with the given packages, readable by libalpm and by pacman itself.
    // Registers it in ctx.repos so install/plan/refresh use it instead of the live system's repositories.
    bool makeRepo(const QString &name, const QList<Pkg> &pkgs)
    {
        const QString repoDir = dir.path() + QStringLiteral("/repo-") + name;
        QDir().mkpath(repoDir);
        QStringList files;
        for (const Pkg &p : pkgs) {
            const QString tarPath = build(p);
            const QString out = repoDir + QStringLiteral("/%1-%2-any.pkg.tar.zst").arg(p.name, p.version);
            QProcess z;
            z.start(QStringLiteral("zstd"),
                    {QStringLiteral("-q"), QStringLiteral("-f"), tarPath, QStringLiteral("-o"), out});
            if (!z.waitForFinished(20000) || z.exitCode() != 0) {
                return false;
            }
            files << out;
        }
        QProcess add;
        add.start(QStringLiteral("repo-add"),
                  QStringList{QStringLiteral("-q"), repoDir + QLatin1Char('/') + name + QStringLiteral(".db.tar.gz")} +
                      files);
        if (!add.waitForFinished(30000) || add.exitCode() != 0) {
            qWarning("repo-add failed: %s", add.readAllStandardError().constData());
            return false;
        }
        for (Wrangler::Alpm::RepoSpec &r : ctx.repos) {
            if (r.name == name) {
                return true; // republished in place; the spec already points here
            }
        }
        Wrangler::Alpm::RepoSpec spec;
        spec.name = name;
        spec.servers = {QStringLiteral("file://") + repoDir};
        spec.sigLevel = 0; // no signatures in a throwaway repo
        ctx.repos.append(spec);
        ctx.architectures = {QStringLiteral("x86_64")};
        ctx.localFileSigLevel = 0;
        ctx.remoteFileSigLevel = 0;
        return true;
    }

    QString version(const QString &name)
    {
        alpm_errno_t err;
        alpm_handle_t *h = alpm_initialize(ctx.root.toUtf8().constData(), ctx.dbPath.toUtf8().constData(), &err);
        alpm_pkg_t *p = h ? alpm_db_get_pkg(alpm_get_localdb(h), name.toUtf8().constData()) : nullptr;
        const QString v = p ? QString::fromUtf8(alpm_pkg_get_version(p)) : QString();
        if (h) {
            alpm_release(h);
        }
        return v;
    }

    QString file(const QString &rel) const { return ctx.root + QLatin1Char('/') + rel; }
};

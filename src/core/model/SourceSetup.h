// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "appimage/AppImagePaths.h"
#include "helper/AlpmOps.h"
#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
#include "jobs/PendingWork.h"
#include "model/Preferences.h"

#include <QHash>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

namespace Wrangler
{
// "Get more sources": finds out which of Flatpak, Snap, the AUR and AppImage this machine is ready for, says exactly
// what switching one on would do, and does it as one task whose output the window follows.
class SourceSetup : public QObject
{
    Q_OBJECT
  public:
    // Everything the controller asks the machine, so tests can answer for it.
    struct Probe {
        std::function<bool(const QString &)> hasExecutable;
        std::function<bool(const QString &)> pathExists;
        std::function<bool()> flathubConfigured;
        std::function<bool(const QString &)> packageInstalled;
        std::function<bool(const QString &)> inRepo;         // a package the configured repositories offer
        std::function<Alpm::Plan(const QStringList &)> plan; // what installing these would do (with a system upgrade)
        std::function<QString()> aurHelper;
        std::function<bool()> multilibEnabled;
        // Is there a file in `dir` that matches one of these patterns (for an AppImage the user keeps somewhere)?
        std::function<bool(const QString &dir, const QStringList &patterns)> hasFile;
        static Probe system();
        // A machine with nothing set up, for demos and screenshots (the fixture data is not about the real one).
        static Probe demo();
    };

    SourceSetup(JobQueue *queue, const Executors &exec, Preferences *prefs, Probe probe, QObject *parent = nullptr);

    // [{id, name, icon, summary, state, stateText, detail, canEnable, action}] for every source.
    //   state: ready | available | needsAur | needsAurSetup | needsMultilib | manual
    //   action: "" | "aur:<package>" (find it in the AUR) | "setupAur" | "setup:<id>" (set that up first)
    Q_INVOKABLE QVariantList sources() const;
    // What switching `id` on would do: {ok, error, title, steps:[{title, detail, commands}], packages, downloadBytes,
    // upgradeCount, systemUpgrade, notes, needsHelper}.
    Q_INVOKABLE QVariantMap preview(const QString &id) const;
    // The same two, worked out on a worker thread (they run pacman-conf, flatpak and the package resolver): the answers
    // arrive via sourcesLoaded and previewLoaded, so the page never waits.
    Q_INVOKABLE void loadSources();
    Q_INVOKABLE void loadPreview(const QString &id);
    // Queues the setup as one task; returns its job id (0 when there is nothing to do or it cannot be done).
    Q_INVOKABLE int enable(const QString &id);
    // Where AppImages go (CurseForge is downloaded into the library), and tests' stand-ins.
    void setAppImagePaths(const AppImagePaths &paths) { m_appImagePaths = paths; }
    void setHome(const QString &home) { m_home = home; }
    void setCurseForgeUrl(const QString &url) { m_curseForgeUrl = url; }

  Q_SIGNALS:
    void sourcesChanged();
    void sourcesLoaded(const QVariantList &sources);
    void previewLoaded(const QString &id, const QVariantMap &plan);
    void setupFinished(const QString &id, bool success);
    void notice(const QString &message);

  private:
    struct StepSpec {
        enum Kind {
            Packages,
            FlathubRemote,
            SnapdService,
            EnableMultilib,
            RefreshDatabases,
            FlatpakApp,
            DownloadAppImage
        } kind = Packages;
        QString title;
        QString detail;
        QStringList commands;
        QStringList targets;   // Packages
        QStringList expected;  // Packages: the plan the user saw
        QString flatpakId;     // FlatpakApp: "org.prismlauncher.PrismLauncher"
        QString url, fileName; // DownloadAppImage
    };
    struct Setup {
        QString id;
        QString name;
        QString state = QStringLiteral("available");
        QString error;
        QList<StepSpec> steps;
        QStringList packages;
        qint64 downloadBytes = 0;
        int upgradeCount = 0;
        bool systemUpgrade = false;
        QStringList notes;
    };
    Setup build(const QString &id, bool withPlan) const;
    static QString nameOf(const QString &id);

    JobQueue *m_queue;
    Executors m_exec;
    Preferences *m_prefs;
    Probe m_probe;
    QHash<int, QString> m_pending; // job id -> source id
    AppImagePaths m_appImagePaths = AppImagePaths::forHome();
    QString m_home;
    QString m_curseForgeUrl =
        QStringLiteral("https://curseforge.overwolf.com/downloads/curseforge-latest-linux.AppImage");
    int m_sourcesGeneration = 0;

    // Last member: waits for background work that uses this object before the rest is destroyed.
    PendingWork m_work;
};
} // namespace Wrangler

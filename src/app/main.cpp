// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "KonsoleLauncher.h"
#include "RestartNotifier.h"
#include "UpdateTray.h"
#include "appimage/AppImageController.h"
#include "backends/CompositeBackend.h"
#include "backends/alpm/AlpmBackend.h"
#include "backends/appimage/AppImageBackend.h"
#include "backends/containers/ContainerBackend.h"
#include "backends/fake/FakeBackend.h"
#include "backends/flatpak/FlatpakBackend.h"
#include "backends/games/GamesBackend.h"
#include "backends/snap/SnapBackend.h"
#include "backends/unmanaged/UnmanagedBackend.h"
#include "catalog/CatalogService.h"
#include "games/ProtonDb.h"
#include "graph/SystemGraph.h"
#include "jobs/Executors.h"
#include "jobs/JobQueue.h"
#include "model/AboutInfo.h"
#include "model/AppDetailsService.h"
#include "model/ContainerController.h"
#include "model/GamesController.h"
#include "model/HistoryModel.h"
#include "model/InstallController.h"
#include "model/InventoryFilterModel.h"
#include "model/ItemListModel.h"
#include "model/Preferences.h"
#include "model/RemovalController.h"
#include "model/SettingsFile.h"
#include "model/SourceReview.h"
#include "model/SourceSetup.h"
#include "model/UnmanagedController.h"
#include "model/UpdateController.h"
#include "updates/RestartMonitor.h"

#include <KAboutData>
#include <KCrash>
#include <KLocalizedQmlContext>
#include <KLocalizedString>
#include <KNotification>

// After the KF headers: it includes KLocalizedString, which must not come before KAboutData here.
#include "CoreTranslator.h"

#include <KDBusService>
#include <QApplication>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QIcon>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkDiskCache>
#include <QQmlApplicationEngine>
#include <QQmlNetworkAccessManagerFactory>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>
#include <memory>

using namespace Qt::StringLiterals;

namespace
{
// Images QML loads from the web (app screenshots) are kept on disk, so a page seen before opens without the network.
class CachingNetworkFactory : public QQmlNetworkAccessManagerFactory
{
  public:
    explicit CachingNetworkFactory(const QString &dir) : m_dir(dir) {}
    QNetworkAccessManager *create(QObject *parent) override
    {
        auto *nam = new QNetworkAccessManager(parent);
        auto *cache = new QNetworkDiskCache(nam);
        cache->setCacheDirectory(m_dir);
        cache->setMaximumCacheSize(200 * 1024 * 1024);
        nam->setCache(cache);
        return nam;
    }

  private:
    QString m_dir;
};
} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    KLocalizedString::setApplicationDomain("wrangler");
    CoreTranslator coreTranslator; // sends the core's QObject::tr() strings through the same catalogue as i18n()
    app.installTranslator(&coreTranslator);
    QCoreApplication::setOrganizationDomain(u"tonyayre.net"_s);

    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(u"org.kde.desktop"_s);
    }

    KAboutData about(u"wrangler"_s, i18n("Wrangler"), QStringLiteral(WRANGLER_VERSION),
                     i18n("See, understand and control all software on your system."), KAboutLicense::GPL_V3,
                     QStringLiteral("© 2026 Tony Ayre"));
    about.setLicense(KAboutLicense::GPL_V3, KAboutLicense::OrLaterVersions); // GPL 3 or later
    about.addAuthor(u"Tony Ayre"_s, QString(), u"me@tonyayre.net"_s);
    about.setHomepage(u"https://github.com/localzuk/Wrangler"_s);
    about.setDesktopFileName(u"net.tonyayre.wrangler"_s);
    about.setBugAddress("https://github.com/localzuk/Wrangler/issues");
    about.setOtherText(i18n("Wrangler brings pacman, Flatpak, Snap, AppImage, the AUR and your Steam, Lutris and "
                            "Heroic games into one window, and shows how it all fits together.\n\n"
                            "Wrangler is an independent project. Steam, Snap, Flathub and the other names shown are "
                            "trademarks of their owners, who do not endorse it."));
    Wrangler::addAboutComponents(about);
    KAboutData::setApplicationData(about);
    QGuiApplication::setWindowIcon(
        QIcon::fromTheme(u"net.tonyayre.wrangler"_s, QIcon::fromTheme(u"system-software-install"_s)));
    KCrash::initialize();

    QQmlApplicationEngine engine;
    KLocalization::setupLocalizedContext(&engine);

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption fakeOpt(u"fake"_s, i18n("Use fixture data instead of the real package managers."));
    QCommandLineOption dumpOpt(u"dump"_s, i18n("Print an inventory summary and exit."));
    parser.addOption(fakeOpt);
    parser.addOption(dumpOpt);
    QCommandLineOption shotOpt(u"screenshot"_s, i18n("Save a screenshot of the window after loading, then exit."),
                               u"file"_s);
    parser.addOption(shotOpt);
    QCommandLineOption pageOpt(u"page"_s,
                               i18n("Start on a page: overview, installed, map, category:<key>, or detail:/deps:/why: "
                                    "followed by an item name."),
                               u"page"_s);
    parser.addOption(pageOpt);
    QCommandLineOption sizeOpt(u"window-size"_s,
                               i18n("Open the window at this size, for example 1280x800 (useful with --screenshot)."),
                               u"WxH"_s);
    parser.addOption(sizeOpt);
    QCommandLineOption sandboxOpt(u"sandbox"_s,
                                  i18n("Keep everything Wrangler writes (library, launchers, icons, settings) under "
                                       "this folder instead of your home. For testing."),
                                  u"folder"_s);
    parser.addOption(sandboxOpt);
    QCommandLineOption dryRunOpt(
        u"dry-run"_s, i18n("Never change the system: removals and cleanups only log the commands they would run."));
    parser.addOption(dryRunOpt);
    QCommandLineOption searchOpt(u"search"_s, i18n("Search the catalogue, print the matching apps and exit."),
                                 u"text"_s);
    parser.addOption(searchOpt);
    QCommandLineOption noSnapOpt(u"no-snap-store"_s, i18n("Do not ask the Snap store about search terms."));
    parser.addOption(noSnapOpt);
    QCommandLineOption trayOpt(u"tray"_s,
                               i18n("Run with an update counter in the system tray and no window until you open it."));
    parser.addOption(trayOpt);
    QCommandLineOption appImageOpt(u"appimage"_s, i18n("Offer to run or import this AppImage."), u"file"_s);
    parser.addOption(appImageOpt);
    QCommandLineOption ovOpt(u"overrides-file"_s,
                             i18n("Where manual categories are stored (default: ~/.config/wrangler/settings.ini)."),
                             u"file"_s);
    parser.addOption(ovOpt);
    parser.process(app);

    // One copy at a time: at login the tray autostart and a restored session can both start Wrangler. The second
    // copy hands over to the first and exits. One-off developer runs (fake data, dumps, screenshots, a sandbox, a
    // dry run) are exempt, so they can run beside the real one.
    std::unique_ptr<KDBusService> single;
    const bool oneOff = parser.isSet(fakeOpt) || parser.isSet(dumpOpt) || parser.isSet(shotOpt) ||
                        parser.isSet(searchOpt) || parser.isSet(sandboxOpt) || parser.isSet(dryRunOpt);
    if (!oneOff) {
        single = std::make_unique<KDBusService>(KDBusService::Unique);
        QObject::connect(single.get(), &KDBusService::activateRequested, &app,
                         [&engine](const QStringList &arguments, const QString &) {
                             // A second quiet start (the tray at login) must not pop the window up.
                             if (arguments.contains(u"--tray"_s) || engine.rootObjects().isEmpty()) {
                                 return;
                             }
                             if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
                                 window->show();
                                 window->raise();
                                 window->requestActivate();
                             }
                         });
    }

    // Wrangler 0.17 and older kept their settings in ~/.config/wranglerrc, the file KDE Frameworks read as the app's
    // own; move them out before anything reads them. Every run that uses the real home moves them, dry runs too,
    // or that run would see none of them.
    const bool keepLegacySettings =
        !parser.isSet(sandboxOpt) &&
        Wrangler::SettingsFile::migrate(Wrangler::SettingsFile::legacyPath(), Wrangler::SettingsFile::defaultPath()) ==
            Wrangler::SettingsFile::Migration::Failed;
    if (keepLegacySettings) {
        qWarning("Could not move the settings to %s; still using %s", qPrintable(Wrangler::SettingsFile::defaultPath()),
                 qPrintable(Wrangler::SettingsFile::legacyPath()));
    }

    Wrangler::AppImagePaths appPaths = parser.isSet(sandboxOpt)
                                           ? Wrangler::AppImagePaths::sandbox(parser.value(sandboxOpt))
                                           : Wrangler::AppImagePaths::forHome();
    if (keepLegacySettings) {
        appPaths.configFile = Wrangler::SettingsFile::legacyPath();
    }
    appPaths.applyConfig(); // the library folder the user chose, if any
    QString overridesFile = parser.value(ovOpt);
    if (overridesFile.isEmpty() && keepLegacySettings) {
        overridesFile = Wrangler::SettingsFile::legacyPath();
    }
    if (overridesFile.isEmpty() && parser.isSet(sandboxOpt)) {
        overridesFile = parser.value(sandboxOpt) + u"/categories-overrides"_s;
    }

    const QString catalogPath =
        parser.isSet(sandboxOpt)
            ? parser.value(sandboxOpt) + u"/cache/catalog.sqlite"_s
            : QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/wrangler/catalog.sqlite"_s;
    if (parser.isSet(searchOpt)) {
        Wrangler::CatalogService catalog(catalogPath);
        Wrangler::CatalogService::Settings st = catalog.settings();
        st.allowSnapStore = !parser.isSet(noSnapOpt);
        catalog.setSettings(st);
        QTextStream out(stdout);
        QElapsedTimer t;
        t.start();
        if (catalog.needsBuild()) {
            QString err;
            out << "building the catalogue index… " << (catalog.rebuildBlocking(&err) ? u"ok"_s : err) << " in "
                << t.elapsed() << " ms (" << catalog.index().count() << " entries)\n";
            t.restart();
        }
        const auto apps = catalog.searchBlocking(parser.value(searchOpt));
        out << apps.size() << " apps in " << t.elapsed() << " ms\n";
        for (const auto &a : apps) {
            out << " - " << a.name << " [" << a.key << "]" << (a.uncertain() ? "  (some matches are guesses)" : "")
                << "\n";
            for (const auto &m : a.members) {
                out << "     " << Wrangler::sourceName(m.ref.source) << ": " << m.ref.id << "  " << m.version
                    << "  from " << m.origin << "  dl " << m.downloadSize << "\n";
            }
        }
        return 0;
    }

    Wrangler::Backend *backend = nullptr;
    Wrangler::AppImageBackend *appImageBackend = nullptr;
    Wrangler::GamesBackend *gamesBackend = nullptr;
    if (parser.isSet(fakeOpt)) {
        backend = new Wrangler::FakeBackend(&app);
    } else {
        auto *composite = new Wrangler::CompositeBackend(&app);
        Wrangler::Categoriser::Options catOptions;
        catOptions.overridesFile = overridesFile;
        composite->setCategoriser(catOptions);
        composite->addBackend(new Wrangler::AlpmBackend);
        composite->addBackend(new Wrangler::FlatpakBackend);
        composite->addBackend(new Wrangler::SnapBackend);
        appImageBackend = new Wrangler::AppImageBackend(appPaths.scanFolders, appPaths.cacheFile);
        composite->addBackend(appImageBackend);
        gamesBackend = new Wrangler::GamesBackend;
        composite->addBackend(gamesBackend);
        composite->addBackend(new Wrangler::ContainerBackend(Wrangler::ContainerEngine::installed()));
        composite->addBackend(new Wrangler::UnmanagedBackend);
        backend = composite;
    }

    if (parser.isSet(dumpOpt)) {
        QElapsedTimer timer;
        timer.start();
        auto future = backend->loadInstalled();
        QFutureWatcher<Wrangler::Inventory> watcher;
        QObject::connect(&watcher, &QFutureWatcherBase::finished, &app, &QCoreApplication::quit);
        watcher.setFuture(future);
        app.exec();
        const Wrangler::Inventory inv = future.result();
        QMap<QString, int> bySource, appsBySource, byCategory, dupes;
        int apps = 0;
        for (const Wrangler::Item &i : inv.items) {
            const QString src = Wrangler::sourceName(i.ref.source);
            ++bySource[src];
            if (i.explicitlyInstalled) {
                ++apps;
                ++appsBySource[src];
            }
            ++byCategory[i.category];
            if (i.duplicate) {
                ++dupes[src];
            }
        }
        QTextStream out(stdout);
        out << "loaded " << inv.items.size() << " items, " << inv.edges.size() << " edges in " << timer.elapsed()
            << " ms\n";
        for (auto it = bySource.cbegin(); it != bySource.cend(); ++it) {
            out << "  " << it.key() << ": " << it.value() << " (explicit " << appsBySource.value(it.key())
                << ", flagged duplicates " << dupes.value(it.key()) << ")\n";
        }
        out << "apps view (explicit): " << apps << "\ncategories:\n";
        for (auto it = byCategory.cbegin(); it != byCategory.cend(); ++it) {
            out << "  " << it.key() << ": " << it.value() << "\n";
        }
        const Wrangler::SystemGraph graph = Wrangler::SystemGraph::build(inv);
        QMap<QString, int> orphansBySource;
        for (int n : graph.orphans()) {
            ++orphansBySource[Wrangler::sourceName(graph.item(n).ref.source)];
        }
        out << "orphans (not needed by anything chosen): " << graph.orphans().size() << "\n";
        for (auto it = orphansBySource.cbegin(); it != orphansBySource.cend(); ++it) {
            out << "  " << it.key() << ": " << it.value() << "\n";
        }
        if (qEnvironmentVariableIsSet("WRANGLER_DUMP_ORPHANS")) {
            for (int n : graph.orphans()) {
                QStringList by;
                for (const auto &l : graph.dependents(n)) {
                    by << graph.item(l.node).name +
                              (l.type == Wrangler::EdgeType::OptDepends ? QStringLiteral("(opt)") : QString());
                }
                out << "  native-orphan: " << graph.item(n).name << " <- " << by.join(QLatin1Char(' ')) << "\n";
            }
        }
        for (int n : graph.orphans()) {
            if (graph.item(n).ref.source != Wrangler::Source::Native) {
                out << "  orphan: " << graph.item(n).name << " [" << Wrangler::sourceName(graph.item(n).ref.source)
                    << "]\n";
            }
        }
        for (const Wrangler::Item &i : inv.items) {
            if (i.duplicate && i.ref.source == Wrangler::Source::AppImage) {
                out << "dup: " << i.path << " -- " << i.duplicateNote << "\n";
            }
        }
        return 0;
    }

    Wrangler::ItemListModel inventory;
    inventory.setBackend(backend);
    inventory.setOverridesFile(overridesFile);
    QObject::connect(backend, &Wrangler::Backend::changed, &inventory, &Wrangler::ItemListModel::reload);
    // Removals: every job goes through one queue (one at a time per package manager), with a persistent log.
    Wrangler::JobQueue jobs;
    const QString jobLog =
        parser.isSet(sandboxOpt)
            ? parser.value(sandboxOpt) + u"/jobs.jsonl"_s
            : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + u"/wrangler/jobs.jsonl"_s;
    jobs.setLogFile(jobLog);
    jobs.setNotifier([](const QString &title, bool ok, const QString &summary) {
        auto *n = new KNotification(ok ? u"jobDone"_s : u"jobFailed"_s);
        n->setComponentName(u"wrangler"_s);
        n->setTitle(title);
        n->setText(summary);
        n->setIconName(ok ? u"dialog-ok"_s : u"dialog-error"_s);
        n->sendEvent();
    });
    QObject::connect(&jobs, &Wrangler::JobQueue::jobFinished, &inventory, &Wrangler::ItemListModel::reload);
    Wrangler::RemovalController removal(&inventory, &jobs,
                                        Wrangler::Executors(parser.isSet(dryRunOpt) || parser.isSet(fakeOpt)
                                                                ? Wrangler::Executors::DryRun
                                                                : Wrangler::Executors::Real),
                                        appPaths);

    // Browse and install: a catalogue index, the user's preferences, and the controller that previews and installs.
    Wrangler::Preferences prefs(appPaths.configFile);
    prefs.setAutostartDir(appPaths.autostart);
    // Where Steam, Lutris and Heroic keep their files: the standard places plus any folders added in Settings. The
    // backend, the Steam update check and the launcher buttons all use the same list, and follow it when it changes.
    auto currentGamePaths = [&prefs] {
        Wrangler::GamePaths gp = Wrangler::GamePaths::system();
        gp.extraFolders = prefs.gameFolders();
        return gp;
    };
    if (gamesBackend) {
        gamesBackend->setPaths(currentGamePaths());
    }
    Wrangler::CatalogService catalogService(catalogPath);
    Wrangler::InstallController installer(&catalogService, &inventory, &jobs, removal.executors(), &removal, &prefs,
                                          appPaths);
    // AUR builds happen in a terminal the user can see and type into.
    KonsoleLauncher terminal;
    installer.setTerminalLauncher(&terminal);
    installer.setReviewDir((parser.isSet(sandboxOpt)
                                ? parser.value(sandboxOpt) + u"/share"_s
                                : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)) +
                           u"/wrangler/aur-reviewed"_s);
    if (!parser.isSet(fakeOpt)) {
        installer.setGamePaths(currentGamePaths());
        // The list KDE publishes for Discover's "Editor's Choice".
        installer.setPicksUrl(u"https://autoconfig.kde.org/discover/featured-5.9.json"_s);
        installer.ensureIndex();
    }
    // Keep the browse results' "installed" marks honest after anything changes.
    QObject::connect(&jobs, &Wrangler::JobQueue::jobFinished, &installer,
                     [&installer] { installer.search(installer.query()); });

    // Cleanup → Preferred sources: apps installed from a source the user ranks lower than one that has them too.
    Wrangler::SourceReview sourceReview(&catalogService, &inventory, &prefs, &installer);

    // App pages: long descriptions, screenshots and links from the catalogue, and what installed Flatpaks may do.
    Wrangler::AppDetailsService appDetails(&catalogService, &prefs);
    if (parser.isSet(fakeOpt)) {
        appDetails.setDetailsSource(&Wrangler::FakeBackend::appDetails);
        appDetails.setPermissionsSource(&Wrangler::FakeBackend::flatpakPermissions);
        appDetails.setSnapSource([](const QString &) { return Wrangler::AppDetails(); }); // no real snapd in a demo
    }
    // Kept for the life of the process: the engine may ask it for a network manager until it is destroyed itself.
    engine.setNetworkAccessManagerFactory(
        new CachingNetworkFactory(QFileInfo(catalogPath).absolutePath() + u"/screenshots"_s));

    // ProtonDB ratings for Windows games, asked only for games on screen and remembered for a week.
    Wrangler::ProtonDb protonDb(QFileInfo(catalogPath).absolutePath() + u"/protondb.json"_s, &prefs);
    if (parser.isSet(fakeOpt)) {
        protonDb.setResponder(&Wrangler::FakeBackend::protonDbAnswer);
    }

    // Games: what Steam, Lutris and Heroic have installed, and a way to open the launcher that manages each.
    Wrangler::GamesController gamesModel(currentGamePaths());
    // Removing one image, container or volume, after saying exactly what that would do.
    Wrangler::ContainerController containerModel(&inventory, &jobs, removal.executors());
    // Removing something installed by hand in /opt or /usr/local, after saying exactly what would be deleted.
    Wrangler::UnmanagedController unmanagedModel(&inventory, &jobs, removal.executors());

    // "Get more sources": what this machine is ready for, and switching Flatpak, Snap, AUR and AppImage support on.
    Wrangler::SourceSetup sourceSetup(&jobs, removal.executors(), &prefs,
                                      parser.isSet(fakeOpt) ? Wrangler::SourceSetup::Probe::demo()
                                                            : Wrangler::SourceSetup::Probe::system());
    sourceSetup.setAppImagePaths(appPaths);
    if (parser.isSet(sandboxOpt)) {
        sourceSetup.setHome(parser.value(sandboxOpt));
    }
    QObject::connect(&sourceSetup, &Wrangler::SourceSetup::setupFinished, &installer,
                     [&installer](const QString &, bool ok) {
                         if (ok) {
                             installer.rebuildIndex(); // a new Flathub or snap store has apps to list
                         }
                     });

    // Updates and history: one combined preview, and one timeline merged from pacman.log, Flatpak and snapd.
    Wrangler::HistoryModel history;
    Wrangler::UpdateController updates(&jobs, removal.executors(), &prefs, &history);
    if (!parser.isSet(fakeOpt)) {
        updates.setGamePaths(currentGamePaths()); // so the Updates page can list what Steam has waiting
    }
    {
        // Folders added or removed in Settings: look again, in the inventory and for Steam's waiting updates.
        auto lastFolders = std::make_shared<QStringList>(prefs.gameFolders());
        QObject::connect(&prefs, &Wrangler::Preferences::changed, &app, [&, lastFolders, currentGamePaths] {
            if (prefs.gameFolders() == *lastFolders) {
                return;
            }
            *lastFolders = prefs.gameFolders();
            const Wrangler::GamePaths gp = currentGamePaths();
            if (gamesBackend) {
                gamesBackend->setPaths(gp);
            }
            gamesModel.setPaths(gp);
            if (!parser.isSet(fakeOpt)) {
                installer.setGamePaths(gp);
                installer.rebuildIndex();
                updates.setGamePaths(gp);
                updates.check();
            }
            inventory.reload();
        });
    }
    if (!parser.isSet(fakeOpt)) {
        history.reload();
    }
    // "Restart needed": remembered across Wrangler restarts until the computer restarts, and shown as a notification
    // that stays on screen until then or until the user closes it.
    Wrangler::RestartMonitor restartMonitor(
        {.stateFile =
             (parser.isSet(sandboxOpt) ? parser.value(sandboxOpt) + u"/share"_s
                                       : QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)) +
             u"/wrangler/restart.json"_s});
    QObject::connect(&updates, &Wrangler::UpdateController::restartAdvised, &restartMonitor,
                     &Wrangler::RestartMonitor::markNeeded);
    QObject::connect(&jobs, &Wrangler::JobQueue::jobFinished, &restartMonitor, &Wrangler::RestartMonitor::recheck);
    QObject::connect(&updates, &Wrangler::UpdateController::checked, &restartMonitor,
                     &Wrangler::RestartMonitor::recheck);
    std::unique_ptr<RestartNotifier> restartNotifier;
    if (!parser.isSet(fakeOpt)) {
        restartNotifier = std::make_unique<RestartNotifier>(&restartMonitor);
    }

    Wrangler::AppImageController appImages(appPaths);
    if (appImageBackend) {
        QObject::connect(&appImages, &Wrangler::AppImageController::libraryChanged, appImageBackend,
                         [appImageBackend, &appImages] { appImageBackend->setFolders(appImages.scanFolders()); });
    }
    QObject::connect(&appImages, &Wrangler::AppImageController::changed, &inventory, &Wrangler::ItemListModel::reload);
    Wrangler::InventoryFilterModel filtered;
    filtered.setSourceModel(&inventory);
    inventory.reload();
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &app, [](const QList<QQmlError> &errors) {
        for (const QQmlError &e : errors) {
            qWarning().noquote() << e.toString();
        }
    });
    // `--fake --page demo-job` follows a pretend download, so the progress page can be seen (and photographed)
    // without a real package manager: a 1.2 GiB download at about 25 MiB/s, then an install.
    QString startupPage = parser.value(pageOpt);
    if (parser.isSet(fakeOpt) && startupPage == QLatin1String("demo-job")) {
        const int demo =
            jobs.enqueue(QStringLiteral("Install krita"), Wrangler::Source::Native,
                         [] {
                             return new Wrangler::FunctionJob([](Wrangler::Job &job) {
                                 const qint64 total = qint64(1.2 * 1024 * 1024 * 1024);
                                 job.log(QStringLiteral("downloading krita-5.2.9-1-x86_64.pkg.tar.zst"));
                                 for (qint64 done = 0; done < total * 6 / 10 && !job.cancelRequested();
                                      done += 25 * 1024 * 1024 / 4) {
                                     job.reportStatus({{QStringLiteral("phase"), QStringLiteral("download")},
                                                       {QStringLiteral("text"),
                                                        QStringLiteral("Downloading krita-5.2.9-1-x86_64.pkg.tar.zst")},
                                                       {QStringLiteral("done"), double(done)},
                                                       {QStringLiteral("total"), double(total)},
                                                       {QStringLiteral("rate"), 25.0 * 1024 * 1024},
                                                       {QStringLiteral("percent"), int(done * 100 / total)}});
                                     QThread::msleep(100);
                                 }
                                 for (int i = 0; i < 600 && !job.cancelRequested(); ++i) {
                                     QThread::msleep(100);
                                 }
                                 return Wrangler::JobOutcome{true, QStringLiteral("Done")};
                             });
                         },
                         {QStringLiteral("pacman -Syu --needed -- krita")});
        startupPage = QStringLiteral("job:") + QString::number(demo);
    }
    engine.setInitialProperties({{u"inventory"_s, QVariant::fromValue(&inventory)},
                                 {u"filtered"_s, QVariant::fromValue(&filtered)},
                                 {u"startup"_s, startupPage},
                                 {u"appImages"_s, QVariant::fromValue(&appImages)},
                                 {u"removal"_s, QVariant::fromValue(&removal)},
                                 {u"installer"_s, QVariant::fromValue(&installer)},
                                 {u"sourceReview"_s, QVariant::fromValue(&sourceReview)},
                                 {u"updates"_s, QVariant::fromValue(&updates)},
                                 {u"history"_s, QVariant::fromValue(&history)},
                                 {u"jobs"_s, QVariant::fromValue(&jobs)},
                                 {u"sourceSetup"_s, QVariant::fromValue(&sourceSetup)},
                                 {u"gamesModel"_s, QVariant::fromValue(&gamesModel)},
                                 {u"containerModel"_s, QVariant::fromValue(&containerModel)},
                                 {u"unmanagedModel"_s, QVariant::fromValue(&unmanagedModel)},
                                 {u"appDetails"_s, QVariant::fromValue(&appDetails)},
                                 {u"protonDb"_s, QVariant::fromValue(&protonDb)},
                                 {u"openAppImage"_s, parser.value(appImageOpt)}});
    engine.loadFromModule(u"net.tonyayre.wrangler"_s, u"Main"_s);
    if (engine.rootObjects().isEmpty()) {
        return -1;
    }
    if (parser.isSet(sizeOpt)) {
        const QStringList wh = parser.value(sizeOpt).split(u'x');
        bool okW = false, okH = false;
        const int w = wh.value(0).toInt(&okW), h = wh.value(1).toInt(&okH);
        if (wh.size() == 2 && okW && okH && w >= 400 && h >= 300 && w <= 8000 && h <= 8000) {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
                window->resize(w, h);
            }
        }
    }
    const bool trayMode = parser.isSet(trayOpt);
    std::unique_ptr<UpdateTray> tray;
    if (trayMode || prefs.trayEnabled()) {
        tray = std::make_unique<UpdateTray>(&updates, &prefs);
        tray->setOpenHandler([&engine] {
            if (!engine.rootObjects().isEmpty()) {
                QMetaObject::invokeMethod(engine.rootObjects().constFirst(), "showUpdates");
            }
        });
        tray->start();
        app.setQuitOnLastWindowClosed(false); // closing the window leaves the icon running
    }
    if (trayMode) {
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
            window->hide();
        }
    }
    if (parser.isSet(shotOpt)) {
        const QString file = parser.value(shotOpt);
        QTimer::singleShot(4000, &app, [&engine, file, &app] {
            auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
            if (window) {
                window->grabWindow().save(file);
            }
            app.quit();
        });
    }
    return app.exec();
}

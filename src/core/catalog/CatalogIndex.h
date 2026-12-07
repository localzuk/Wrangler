// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "catalog/AppDetails.h"
#include "catalog/CatalogTypes.h"
#include "catalog/Ratings.h"

#include <QDateTime>
#include <QList>

namespace Wrangler
{
// SQLite + FTS5 index of everything installable: pacman sync repos joined with AppStream data, Flathub, cached
// snap store answers and (optionally) the AppImageHub feed. Reads are cheap; the index is rebuilt in the
// background and swapped in atomically, so a search never sees a half-built file.
class CatalogIndex
{
  public:
    struct BuildOptions {
        QString alpmRoot = QStringLiteral("/");
        QString alpmDbPath = QStringLiteral("/var/lib/pacman");
        QStringList repos; // sync repositories in priority order; empty: ask `pacman-conf --repo-list`
        bool readPacman = true;
        bool readAppStream = true;      // OS catalogue (pacman packages) and Flatpak remotes
        QList<CatalogEntry> extra;      // injected entries, for tests and the AppImageHub feed
        QHash<QString, Rating> ratings; // by ratingKey(appstream id); applied to every entry with that id
        QList<AppDetails> extraDetails; // injected app details, for tests
    };

    explicit CatalogIndex(const QString &path) : m_path(path) {}
    QString path() const { return m_path; }

    bool exists() const;
    // An index built by an older Wrangler lacks columns the queries now ask for; it has to be rebuilt.
    bool schemaCurrent() const;
    // Ratings arrive on their own schedule: write them into the index as it is, without a rebuild.
    void applyRatings(const QHash<QString, Rating> &ratings);
    QDateTime builtAt() const;
    int count(int source = -1) const;

    // Ranked full-text search. The last word matches as a prefix ("kri" finds Krita). `sourceMask` bit N = Source N.
    QList<CatalogEntry> search(const QString &text, int limit = 300, quint32 sourceMask = 0xFFFF) const;
    // Exploring by category: how many distinct apps carry any of the given freedesktop categories, and those apps'
    // entries (A to Z, optionally narrowed to names/keywords containing `filter`). Only entries with real AppStream
    // categories take part, so nothing is guessed.
    // With `invert`, it is the entries that carry none of the given categories (including those with none at all).
    int categoryCount(const QStringList &rawCategories, quint32 sourceMask = 0xFFFF, bool invert = false) const;
    QList<CatalogEntry> inCategory(const QStringList &rawCategories, const QString &filter = {}, int limit = 600,
                                   quint32 sourceMask = 0xFFFF, bool invert = false) const;
    // Entries that may be the same app as `entry` from other sources: same AppStream id, same launchable, or same
    // normalised name. The Matcher decides which of them really are.
    QList<CatalogEntry> related(const CatalogEntry &entry) const;
    CatalogEntry find(Source source, const QString &ref) const;
    // An app's long description, screenshots and links, by AppStream id ("org.kde.krita"; a ".desktop" ending is
    // ignored). Flathub's and the distribution's data can differ: `preferFlatpak` says which to try first. Empty when
    // AppStream has nothing more than the summary.
    AppDetails details(const QString &appstreamId, bool preferFlatpak = false) const;

    // Answers from online sources (snap store, AUR) are fetched one query at a time, so they are cached by query.
    QList<CatalogEntry> cachedEntries(Source source, const QString &query, qint64 maxAgeSeconds) const;
    void cacheEntries(Source source, const QString &query, const QList<CatalogEntry> &entries);
    // Snap store answers are only fetched online, one query at a time, so they are cached here.
    QList<CatalogEntry> cachedSnaps(const QString &query, qint64 maxAgeSeconds) const;
    void cacheSnaps(const QString &query, const QList<CatalogEntry> &entries);

    // Builds a fresh index next to `path` and moves it into place. Blocking; run on a worker thread.
    static bool rebuild(const QString &path, const BuildOptions &options, QString *error = nullptr);
    // `flatpak remote-ls --columns=ref,installed-size,download-size` output: ref -> {installed, download} bytes.
    static QHash<QString, QPair<qint64, qint64>> parseFlatpakSizes(const QByteArray &output);
    // The same output with a fourth column, `version`: ref -> version, for the refs that state one.
    static QHash<QString, QString> parseFlatpakVersions(const QByteArray &output);
    // Every desktop application AppStream describes (it has an id and categories), from the sources in the mask.
    QList<CatalogEntry> desktopApps(quint32 sourceMask) const;
    static QString normalise(const QString &s); // lowercase letters and digits only, for name matching

  private:
    QString m_path;
};
} // namespace Wrangler

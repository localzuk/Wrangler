// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "history/HistoryEntry.h"

#include "backends/snap/SnapBackend.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace Wrangler
{
namespace
{
QDateTime parsePacmanTime(const QString &ts)
{
    // 2026-11-14T21:30:05+0100
    QDateTime d = QDateTime::fromString(ts, QStringLiteral("yyyy-MM-dd'T'HH:mm:ssttt"));
    if (!d.isValid()) {
        d = QDateTime::fromString(ts, Qt::ISODate);
    }
    if (!d.isValid() && ts.size() >= 24) { // +0100 without a colon
        d = QDateTime::fromString(ts.left(22) + QLatin1Char(':') + ts.mid(22), Qt::ISODate);
    }
    return d;
}

// flatpak history prints the time in the locale's format; accept the shapes it uses.
QDateTime parseLooseTime(const QString &text)
{
    const QString t = text.trimmed();
    for (const char *fmt : {"yyyy-MM-dd HH:mm:ss", "yyyy-MM-dd HH:mm", "yyyy-MM-dd'T'HH:mm:ss", "MMM d HH:mm:ss",
                            "MMM dd HH:mm:ss", "MMM d yyyy HH:mm:ss"}) {
        QDateTime d = QLocale::c().toDateTime(t, QString::fromLatin1(fmt));
        if (d.isValid()) {
            if (!QString::fromLatin1(fmt).contains(QLatin1String("yyyy")) && d.date().year() == 1900) {
                d = d.addYears(QDate::currentDate().year() -
                               1900); // no year given: assume this one, or last if that is in the future
                if (d > QDateTime::currentDateTime().addDays(1)) {
                    d = d.addYears(-1);
                }
            }
            return d;
        }
    }
    QDateTime d = QDateTime::fromString(t, Qt::ISODate);
    if (!d.isValid()) {
        d = QLocale().toDateTime(t, QLocale::ShortFormat);
    }
    return d;
}
} // namespace

QList<HistoryEntry> parsePacmanLog(const QByteArray &log)
{
    static const QRegularExpression re(QStringLiteral(
        "^\\[([^\\]]+)\\] \\[ALPM\\] (installed|upgraded|downgraded|reinstalled|removed) (\\S+) \\(([^)]*)\\)"));
    QList<HistoryEntry> out;
    for (const QByteArray &raw : log.split('\n')) {
        if (!raw.contains("[ALPM]")) {
            continue;
        }
        const auto m = re.match(QString::fromUtf8(raw));
        if (!m.hasMatch()) {
            continue;
        }
        HistoryEntry e;
        e.time = parsePacmanTime(m.captured(1));
        e.source = Source::Native;
        e.name = m.captured(3);
        const QString verb = m.captured(2), v = m.captured(4);
        if (verb == QLatin1String("installed")) {
            e.action = QStringLiteral("install");
            e.to = v;
        } else if (verb == QLatin1String("removed")) {
            e.action = QStringLiteral("remove");
            e.from = v;
        } else if (verb == QLatin1String("reinstalled")) {
            e.action = QStringLiteral("reinstall");
            e.to = v;
        } else {
            e.action = verb == QLatin1String("upgraded") ? QStringLiteral("upgrade") : QStringLiteral("downgrade");
            e.from = v.section(QLatin1String(" -> "), 0, 0);
            e.to = v.section(QLatin1String(" -> "), 1);
        }
        if (e.time.isValid()) {
            out.append(e);
        }
    }
    return out;
}

QList<HistoryEntry> parseFlatpakHistory(const QString &text)
{
    QList<HistoryEntry> out;
    for (const QString &line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        const QStringList f = line.split(QLatin1Char('\t'));
        if (f.size() < 3) {
            continue;
        }
        HistoryEntry e;
        e.time = parseLooseTime(f.at(0));
        e.source = Source::Flatpak;
        const QString change = f.at(1).trimmed().toLower();
        e.action = change == QLatin1String("install")     ? QStringLiteral("install")
                   : change == QLatin1String("update")    ? QStringLiteral("upgrade")
                   : change == QLatin1String("uninstall") ? QStringLiteral("remove")
                                                          : QStringLiteral("other");
        const QString ref = f.at(2).trimmed();
        e.name = ref.contains(QLatin1Char('/')) ? ref.section(QLatin1Char('/'), 1, 1) : ref;
        if (ref.contains(QLatin1Char('/'))) {
            e.to = ref.section(QLatin1Char('/'), 3, 3); // the branch is the nearest thing to a version
        }
        QStringList detail;
        if (f.size() > 3 && !f.at(3).trimmed().isEmpty()) {
            detail << f.at(3).trimmed();
        }
        if (f.size() > 4 && !f.at(4).trimmed().isEmpty()) {
            detail << f.at(4).trimmed();
        }
        e.detail = detail.join(QStringLiteral(", "));
        if (e.time.isValid() && !e.name.isEmpty()) {
            out.append(e);
        }
    }
    return out;
}

QList<HistoryEntry> parseSnapChanges(const QByteArray &json)
{
    QList<HistoryEntry> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json).object().value(QLatin1String("result")).toArray()) {
        const QJsonObject o = v.toObject();
        const QString kind = o.value(QLatin1String("kind")).toString();
        const QString status = o.value(QLatin1String("status")).toString();
        QString action;
        if (kind == QLatin1String("install-snap")) {
            action = QStringLiteral("install");
        } else if (kind == QLatin1String("remove-snap")) {
            action = QStringLiteral("remove");
        } else if (kind == QLatin1String("refresh-snap") || kind == QLatin1String("auto-refresh")) {
            action = QStringLiteral("upgrade");
        } else if (kind == QLatin1String("revert-snap")) {
            action = QStringLiteral("downgrade");
        } else {
            continue; // connect/disconnect, aliases, and so on are not package history
        }
        QDateTime when = QDateTime::fromString(o.value(QLatin1String("ready-time")).toString(), Qt::ISODate);
        if (!when.isValid()) {
            when = QDateTime::fromString(o.value(QLatin1String("spawn-time")).toString(), Qt::ISODate);
        }
        QStringList names;
        for (const QJsonValue &n :
             o.value(QLatin1String("data")).toObject().value(QLatin1String("snap-names")).toArray()) {
            names << n.toString();
        }
        if (names.isEmpty()) {
            continue;
        }
        for (const QString &n : std::as_const(names)) {
            HistoryEntry e;
            e.time = when;
            e.source = Source::Snap;
            e.action = action;
            e.name = n;
            e.detail = status == QLatin1String("Done") ? QString() : QObject::tr("did not finish (%1)").arg(status);
            if (e.time.isValid()) {
                out.append(e);
            }
        }
    }
    return out;
}

QList<HistoryEntry> readPacmanLog(const QString &path, int maxEntries)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    QList<HistoryEntry> all = parsePacmanLog(f.readAll());
    if (all.size() > maxEntries) {
        all = all.mid(all.size() - maxEntries);
    }
    return all;
}

QList<HistoryEntry> readFlatpakHistory()
{
    if (QStandardPaths::findExecutable(QStringLiteral("flatpak")).isEmpty()) {
        return {};
    }
    QProcess p;
    p.start(QStringLiteral("flatpak"),
            {QStringLiteral("history"), QStringLiteral("--columns=time,change,ref,remote,installation")});
    p.closeWriteChannel();
    if (!p.waitForFinished(15000) || p.exitCode() != 0) {
        return {};
    }
    return parseFlatpakHistory(QString::fromUtf8(p.readAllStandardOutput()));
}

QList<HistoryEntry> readSnapChanges(const QString &socketPath)
{
    return parseSnapChanges(SnapBackend::httpGet(socketPath, QStringLiteral("/v2/changes?select=all")));
}

QList<HistoryEntry> mergeHistory(const QList<QList<HistoryEntry>> &sources)
{
    QList<HistoryEntry> all;
    for (const auto &s : sources) {
        all += s;
    }
    std::stable_sort(all.begin(), all.end(),
                     [](const HistoryEntry &a, const HistoryEntry &b) { return a.time > b.time; });
    return all;
}
} // namespace Wrangler

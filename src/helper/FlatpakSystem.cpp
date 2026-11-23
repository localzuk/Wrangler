// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/FlatpakSystem.h"

#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>

namespace Wrangler::Alpm
{
namespace
{
Result failure(const QString &message)
{
    Result r;
    r.error = message;
    return r;
}

QProcessEnvironment cleanEnvironment()
{
    // As root, from a service: nothing from the caller's environment is trusted or needed.
    QProcessEnvironment env;
    env.insert(QStringLiteral("PATH"), QStringLiteral("/usr/bin:/bin"));
    env.insert(QStringLiteral("LANG"), QStringLiteral("C.UTF-8"));
    env.insert(QStringLiteral("HOME"), QStringLiteral("/root"));
    return env;
}
} // namespace

bool validFlatpakRef(const QString &ref)
{
    static const QRegularExpression re(
        QStringLiteral("^(app|runtime)/[A-Za-z0-9][A-Za-z0-9._-]*/[A-Za-z0-9_]+/[A-Za-z0-9][A-Za-z0-9._-]*$"));
    return ref.size() <= 200 && re.match(ref).hasMatch();
}

Result updateSystemFlatpaks(const Context &ctx, const QStringList &refs, const QString &program)
{
    if (refs.isEmpty()) {
        return failure(QStringLiteral("There is nothing to update"));
    }
    if (refs.size() > 500) {
        return failure(QStringLiteral("Too many Flatpak items at once"));
    }
    for (const QString &r : refs) {
        if (!validFlatpakRef(r)) {
            return failure(QStringLiteral("Refusing \"%1\": it is not a plain Flatpak reference").arg(r));
        }
    }
    if (!QFileInfo(program).isExecutable()) {
        return failure(QStringLiteral("Flatpak is not installed"));
    }

    // Only what is installed system-wide right now. `flatpak update` would refuse the rest anyway; this makes the
    // helper's promise its own rather than flatpak's.
    QProcess list;
    list.setProcessEnvironment(cleanEnvironment());
    // --all: without it `flatpak list` leaves out runtimes, and with them the language packs (.Locale) and platforms
    // that make up most of an update.
    list.start(program, {QStringLiteral("list"), QStringLiteral("--system"), QStringLiteral("--all"),
                         QStringLiteral("--columns=application,arch,branch")});
    if (!list.waitForFinished(60000) || list.exitCode() != 0) {
        return failure(QStringLiteral("Could not list the system-wide Flatpak items"));
    }
    QSet<QString> installed;
    for (const QString &line : QString::fromUtf8(list.readAllStandardOutput()).split(QLatin1Char('\n'))) {
        const QStringList cols = line.split(QLatin1Char('\t'));
        if (cols.size() >= 3) {
            installed.insert(cols.at(0).trimmed() + QLatin1Char('/') + cols.at(1).trimmed() + QLatin1Char('/') +
                             cols.at(2).trimmed());
        }
    }
    for (const QString &r : refs) {
        const QStringList p = r.split(QLatin1Char('/'));
        if (!installed.contains(p.at(1) + QLatin1Char('/') + p.at(2) + QLatin1Char('/') + p.at(3))) {
            return failure(QStringLiteral("%1 is not installed system-wide, so it is not updated here").arg(r));
        }
    }

    QProcess update;
    update.setProcessEnvironment(cleanEnvironment());
    update.setProcessChannelMode(QProcess::MergedChannels);
    update.start(program, QStringList{QStringLiteral("update"), QStringLiteral("--system"),
                                      QStringLiteral("--noninteractive"), QStringLiteral("--assumeyes")} +
                              refs);
    if (!update.waitForStarted(10000)) {
        return failure(QStringLiteral("Could not start Flatpak"));
    }
    QByteArray pending;
    auto drain = [&](bool all) {
        pending += update.readAll();
        qsizetype nl;
        while ((nl = pending.indexOf('\n')) >= 0) {
            const QString line = QString::fromUtf8(pending.left(nl)).trimmed();
            pending.remove(0, nl + 1);
            if (!line.isEmpty() && ctx.log) {
                ctx.log(line);
            }
        }
        if (all && !pending.trimmed().isEmpty() && ctx.log) {
            ctx.log(QString::fromUtf8(pending).trimmed());
            pending.clear();
        }
    };
    while (!update.waitForFinished(1000)) {
        drain(false);
    }
    drain(true);
    Result r;
    r.ok = update.exitStatus() == QProcess::NormalExit && update.exitCode() == 0;
    if (!r.ok) {
        r.error = QStringLiteral("The Flatpak update failed (exit code %1)").arg(update.exitCode());
    }
    r.affected = refs;
    return r;
}
} // namespace Wrangler::Alpm

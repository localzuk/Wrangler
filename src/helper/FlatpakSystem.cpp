// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "helper/FlatpakSystem.h"

#include <QFileInfo>
#include <QHash>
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
    // What the update would do includes things that are not installed yet: a newer graphics driver extension or a
    // new theme style is a new item beside the old one. `flatpak update` refuses those by name ("not installed"), but
    // it is exactly what a plain `flatpak update` would install, so they are installed here, from the remote that
    // offers them.
    QStringList toUpdate, toInstall;
    for (const QString &r : refs) {
        const QStringList p = r.split(QLatin1Char('/'));
        (installed.contains(p.at(1) + QLatin1Char('/') + p.at(2) + QLatin1Char('/') + p.at(3)) ? toUpdate : toInstall)
            << r;
    }

    QHash<QString, QString> origin; // ref -> remote
    if (!toInstall.isEmpty()) {
        QProcess remote;
        remote.setProcessEnvironment(cleanEnvironment());
        remote.start(program, {QStringLiteral("remote-ls"), QStringLiteral("--system"), QStringLiteral("--all"),
                               QStringLiteral("--columns=ref,origin")});
        if (remote.waitForFinished(120000) && remote.exitCode() == 0) {
            for (const QString &line : QString::fromUtf8(remote.readAllStandardOutput()).split(QLatin1Char('\n'))) {
                const QStringList cols = line.split(QLatin1Char('\t'));
                if (cols.size() >= 2) {
                    origin.insert(cols.at(0).trimmed(), cols.at(1).trimmed());
                }
            }
        }
    }
    static const QRegularExpression remoteName(QStringLiteral("^[A-Za-z0-9][A-Za-z0-9._-]*$"));
    QHash<QString, QStringList> installFrom; // remote -> refs
    for (const QString &r : toInstall) {
        const QString o = origin.value(r);
        if (o.isEmpty() || !remoteName.match(o).hasMatch()) {
            if (ctx.log) {
                ctx.log(QStringLiteral("%1 is not installed and no remote offers it, so it was left alone.").arg(r));
            }
        } else {
            installFrom[o] << r;
        }
    }
    if (toUpdate.isEmpty() && installFrom.isEmpty()) {
        Result nothing;
        nothing.ok = true;
        return nothing;
    }

    // Runs flatpak with the arguments, streaming its output to the log; true on exit code 0.
    auto run = [&](const QStringList &args, QString *why) {
        QProcess proc;
        proc.setProcessEnvironment(cleanEnvironment());
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(program, args);
        if (!proc.waitForStarted(10000)) {
            *why = QStringLiteral("Could not start Flatpak");
            return false;
        }
        QByteArray pending;
        auto drain = [&](bool all) {
            pending += proc.readAll();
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
        while (!proc.waitForFinished(1000)) {
            drain(false);
        }
        drain(true);
        if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
            *why = QStringLiteral("Flatpak failed (exit code %1)").arg(proc.exitCode());
            return false;
        }
        return true;
    };

    Result r;
    QString why;
    bool ok = true;
    if (!toUpdate.isEmpty()) {
        ok = run(QStringList{QStringLiteral("update"), QStringLiteral("--system"), QStringLiteral("--noninteractive"),
                             QStringLiteral("--assumeyes")} +
                     toUpdate,
                 &why);
    }
    QStringList installed2;
    for (auto it = installFrom.cbegin(); ok && it != installFrom.cend(); ++it) {
        ok = run(QStringList{QStringLiteral("install"), QStringLiteral("--system"), QStringLiteral("--noninteractive"),
                             QStringLiteral("--assumeyes"), it.key()} +
                     it.value(),
                 &why);
        if (ok) {
            installed2 += it.value();
        }
    }
    r.ok = ok;
    if (!ok) {
        r.error = why.replace(QStringLiteral("Flatpak failed"), QStringLiteral("The Flatpak update failed"));
    }
    r.affected = toUpdate + installed2;
    return r;
}
} // namespace Wrangler::Alpm

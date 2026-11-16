// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/RunnerSearch.h"

#include <KLocalizedString>
#include <KPluginFactory>
#include <KRunner/AbstractRunner>
#include <KRunner/QueryMatch>
#include <KRunner/RunnerContext>

#include <QProcess>
#include <QStandardPaths>

using namespace Qt::StringLiterals;

class WranglerRunner : public KRunner::AbstractRunner
{
    Q_OBJECT
  public:
    WranglerRunner(QObject *parent, const KPluginMetaData &metaData) : KRunner::AbstractRunner(parent, metaData)
    {
        addSyntax(u":q:"_s, i18n("Find software to install or manage in Wrangler"));
    }

    void match(KRunner::RunnerContext &context) override
    {
        const QString index =
            QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + u"/wrangler/catalog.sqlite"_s;
        QList<KRunner::QueryMatch> matches;
        for (const Wrangler::RunnerHit &h : Wrangler::runnerSearch(index, context.query())) {
            KRunner::QueryMatch m(this);
            m.setId(h.key);
            m.setText(i18n("Install or manage %1", h.title));
            m.setSubtext(h.subtitle);
            m.setIconName(h.icon);
            m.setRelevance(h.relevance);
            m.setCategoryRelevance(KRunner::QueryMatch::CategoryRelevance::Low);
            m.setData(Wrangler::runnerPageArgument(h));
            matches.append(m);
        }
        context.addMatches(matches);
    }

    void run(const KRunner::RunnerContext &, const KRunner::QueryMatch &match) override
    {
        QProcess::startDetached(u"wrangler"_s, {u"--page"_s, match.data().toString()});
    }
};

K_PLUGIN_CLASS_WITH_JSON(WranglerRunner, "wranglerrunner.json")

#include "wranglerrunner.moc"

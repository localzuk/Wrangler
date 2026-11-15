// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "categorise/Categoriser.h"
#include "categorise/DesktopFile.h"
#include "categorise/Yaml.h"
#include <QJsonArray>
#include <QJsonObject>

#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

using namespace Wrangler;

namespace
{
Item native(const char *name)
{
    Item i;
    i.ref = {Source::Native, QString::fromLatin1(name)};
    i.name = QString::fromLatin1(name);
    return i;
}
} // namespace

class CategoriserTest : public QObject
{
    Q_OBJECT
    QTemporaryDir m_dir;

    Categoriser make()
    {
        Categoriser::Options o;
        o.useAppStream = false;
        o.overridesFile = m_dir.filePath(QStringLiteral("wranglerrc"));
        return Categoriser(o);
    }

  private Q_SLOTS:
    void nameRules()
    {
        const Categoriser c = make();
        struct Case {
            const char *name;
            Kind kind;
        };
        for (const Case &t : {Case{"lib32-mesa", Kind::Library}, Case{"python-numpy", Kind::LanguageModule},
                              Case{"ttf-dejavu", Kind::Font}, Case{"linux-cachyos", Kind::KernelBoot},
                              Case{"nvidia-dkms", Kind::DriverFirmware}}) {
            Item i = native(t.name);
            c.classify(i);
            QVERIFY2(i.kind == t.kind, t.name);
            QVERIFY2(i.categoryReason.startsWith(QLatin1String("rule:")), qPrintable(i.categoryReason));
        }
    }

    void desktopFileMakesAnApplication()
    {
        const Categoriser c = make();
        Item i = native("krita");
        i.hasDesktopEntry = true;
        i.desktopCategories = {QStringLiteral("Qt"), QStringLiteral("KDE"), QStringLiteral("Graphics")};
        c.classify(i);
        QCOMPARE(i.kind, Kind::Application);
        QCOMPARE(i.category, QStringLiteral("Graphics"));
        QCOMPARE(i.categoryReason, QStringLiteral("from .desktop file"));

        Item t = native("htop");
        t.hasDesktopEntry = true;
        t.terminalApp = true;
        t.desktopCategories = {QStringLiteral("System")};
        c.classify(t);
        QCOMPARE(t.kind, Kind::CliTool);
    }

    void groupsAndLayout()
    {
        const Categoriser c = make();
        Item g = native("plasma-workspace");
        g.groups = {QStringLiteral("plasma")};
        c.classify(g);
        QCOMPARE(g.kind, Kind::DesktopComponent);

        Item bin = native("ripgrep");
        bin.pathHints = {QStringLiteral("bin")};
        c.classify(bin);
        QCOMPARE(bin.kind, Kind::CliTool);

        Item so = native("zstd-thing");
        so.pathHints = {QStringLiteral("lib")};
        c.classify(so);
        QCOMPARE(so.kind, Kind::Library);
    }

    void fallbackIsUncategorised()
    {
        const Categoriser c = make();
        Item i = native("mystery-data");
        c.classify(i);
        QCOMPARE(i.category, QStringLiteral("Uncategorised"));
    }

    void userOverrideWins()
    {
        {
            QSettings s(m_dir.filePath(QStringLiteral("wranglerrc")), QSettings::IniFormat);
            s.beginGroup(QStringLiteral("Overrides"));
            s.setValue(Categoriser::overrideKey({Source::Native, QStringLiteral("python-numpy")}),
                       QStringLiteral("Application;Science"));
        }
        const Categoriser c = make();
        Item i = native("python-numpy");
        c.classify(i);
        QCOMPARE(i.kind, Kind::Application);
        QCOMPARE(i.category, QStringLiteral("Science"));
        QCOMPARE(i.categoryReason, QStringLiteral("user override"));
    }

    void nonNativeKeepsBackendKind()
    {
        const Categoriser c = make();
        Item rt;
        rt.ref = {Source::Flatpak, QStringLiteral("runtime/org.kde.Platform/x86_64/6.8@system")};
        rt.name = QStringLiteral("KDE Platform");
        rt.kind = Kind::Runtime;
        c.classify(rt);
        QCOMPARE(rt.kind, Kind::Runtime);
        QCOMPARE(rt.category, QStringLiteral("Flatpak runtimes"));
    }

    void parsesYaml()
    {
        QString err;
        const QJsonObject o =
            parseYaml("a: 1\nlist:\n  - x\n  - {k: \"*-v\", n: two words}\n# comment\n", &err).toObject();
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(o.value(QLatin1String("a")).toString(), QStringLiteral("1"));
        const QJsonArray l = o.value(QLatin1String("list")).toArray();
        QCOMPARE(l.size(), 2);
        QCOMPARE(l.at(1).toObject().value(QLatin1String("k")).toString(), QStringLiteral("*-v"));
        QCOMPARE(l.at(1).toObject().value(QLatin1String("n")).toString(), QStringLiteral("two words"));

        QString bad;
        QVERIFY(parseYaml("a: [unclosed\n", &bad).isNull());
        QVERIFY(!bad.isEmpty());
    }

    void shippedRulesFileLoads()
    {
        QFile f(QStringLiteral(":/wrangler/categories.yaml"));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QString err;
        const QJsonObject o = parseYaml(f.readAll(), &err).toObject();
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QVERIFY(o.value(QLatin1String("rules")).toArray().size() > 30);
        QVERIFY(o.value(QLatin1String("groups")).toObject().contains(QLatin1String("plasma")));
    }

    void parsesDesktopEntry()
    {
        const DesktopInfo d = parseDesktopData(
            "[Desktop Entry]\nName=Foo\nName[de]=Fuh\nCategories=Qt;Graphics;\nTerminal=true\n[Desktop Action "
            "x]\nName=No\n");
        QVERIFY(d.valid);
        QCOMPARE(d.name, QStringLiteral("Foo"));
        QCOMPARE(d.categories, (QStringList{QStringLiteral("Qt"), QStringLiteral("Graphics")}));
        QVERIFY(d.terminal);
    }
};

QTEST_GUILESS_MAIN(CategoriserTest)
#include "tst_categoriser.moc"

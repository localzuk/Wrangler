// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QtTest>

#ifndef WRANGLER_SOURCE_DIR
#error "WRANGLER_SOURCE_DIR must point at the source tree"
#endif

// A static audit of the QML and C++ sources: the things that are easy to get wrong and easy to check without
// running the UI: icons that do not exist, controls a screen reader cannot name, text that cannot be translated.
class UiAuditTest : public QObject
{
    Q_OBJECT

    static QStringList qmlFiles()
    {
        QStringList out;
        QDirIterator it(QStringLiteral(WRANGLER_SOURCE_DIR "/src/app/qml"), {QStringLiteral("*.qml")}, QDir::Files);
        while (it.hasNext()) {
            out << it.next();
        }
        out.sort();
        return out;
    }

    static QString read(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    }

    // The text of the `{ ... }` block that starts at the first '{' at or after `from`.
    static QString block(const QString &s, qsizetype from)
    {
        const qsizetype open = s.indexOf(QLatin1Char('{'), from);
        if (open < 0) {
            return {};
        }
        int depth = 0;
        for (qsizetype i = open; i < s.size(); ++i) {
            if (s.at(i) == QLatin1Char('{')) {
                ++depth;
            } else if (s.at(i) == QLatin1Char('}') && --depth == 0) {
                return s.mid(open, i - open + 1);
            }
        }
        return {};
    }

    static int lineOf(const QString &s, qsizetype pos) { return int(s.left(pos).count(QLatin1Char('\n'))) + 1; }

    static QSet<QString> installedIcons()
    {
        QSet<QString> names;
        // The theme, plus the icons Wrangler ships itself (data/icons, installed into hicolor), so the check does
        // not depend on a copy of Wrangler already being installed on the machine running it.
        for (const char *root :
             {"/usr/share/icons/breeze", "/usr/share/icons/hicolor", WRANGLER_SOURCE_DIR "/data/icons"}) {
            QDirIterator it(QString::fromLatin1(root), {QStringLiteral("*.svg"), QStringLiteral("*.png")}, QDir::Files,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                it.next();
                names.insert(it.fileInfo().completeBaseName());
            }
        }
        return names;
    }

  private Q_SLOTS:
    void everyIconNameExistsInTheBreezeTheme()
    {
        const QSet<QString> have = installedIcons();
        if (have.size() < 500) {
            QSKIP("the Breeze icon theme is not installed");
        }
        static const QRegularExpression lineWithIcon(
            QStringLiteral("(icon\\.name|iconName|Icon\\s*\\{[^}]*source|source)\\s*:(?<rest>.*)"));
        static const QRegularExpression literal(QStringLiteral("\"([a-z][a-z0-9]*(?:-[a-z0-9]+)+|[a-z]{3,})\""));
        QStringList missing;
        auto check = [&](const QString &where, const QString &line) {
            const auto m = lineWithIcon.match(line);
            if (!m.hasMatch() || line.contains(QLatin1String("i18n")) ||
                line.contains(QLatin1String("Qt.resolvedUrl"))) {
                return;
            }
            // `x === "upgrade"` compares against a word; it is not an icon name.
            static const QRegularExpression comparison(QStringLiteral("[!=]==?\\s*\"[^\"]*\""));
            QString rest = m.captured(QStringLiteral("rest"));
            rest.remove(comparison);
            auto it = literal.globalMatch(rest);
            while (it.hasNext()) {
                const QString name = it.next().captured(1);
                if (name == QLatin1String("monospace") || name == QLatin1String("true") ||
                    name == QLatin1String("false") || name == QLatin1String("white") || name == QLatin1String("none")) {
                    continue;
                }
                if (!have.contains(name)) {
                    missing << where + QStringLiteral(": ") + name;
                }
            }
        };
        for (const QString &f : qmlFiles()) {
            const QStringList lines = read(f).split(QLatin1Char('\n'));
            for (qsizetype i = 0; i < lines.size(); ++i) {
                // Only lines that talk about icons: icon.name, iconName, or a `source:` next to an icon-ish name.
                const QString &l = lines.at(i);
                if (l.contains(QLatin1String("icon.name")) || l.contains(QLatin1String("iconName")) ||
                    (l.contains(QLatin1String("source:")) &&
                     l.contains(QRegularExpression(QStringLiteral("\"[a-z]+-[a-z-]+\"|\"[a-z]{4,}\""))) &&
                     !l.contains(QLatin1String("source: modelData")))) {
                    check(QFileInfo(f).fileName() + QLatin1Char(':') + QString::number(i + 1), l);
                }
            }
        }
        // And in C++: QIcon::fromTheme("…"), setIconByName("…"), setIconName("…").
        static const QRegularExpression cppIcon(
            QStringLiteral("(fromTheme|setIconByName|setIconName|setWindowIcon)\\(\\s*u?\"([a-z0-9-]+)\"(_s)?"));
        QDirIterator cpp(QStringLiteral(WRANGLER_SOURCE_DIR "/src"), {QStringLiteral("*.cpp")}, QDir::Files,
                         QDirIterator::Subdirectories);
        while (cpp.hasNext()) {
            const QString f = cpp.next();
            const QString text = read(f);
            auto it = cppIcon.globalMatch(text);
            while (it.hasNext()) {
                const QString name = it.next().captured(2);
                if (!have.contains(name)) {
                    missing << QFileInfo(f).fileName() + QStringLiteral(": ") + name;
                }
            }
        }
        QVERIFY2(missing.isEmpty(), qPrintable(QStringLiteral("icons that are not in the Breeze theme:\n  ") +
                                               missing.join(QStringLiteral("\n  "))));
    }

    void everyButtonAndFieldHasAnAccessibleName()
    {
        QStringList problems;
        // Controls that need a name a screen reader can speak: their own text, an Accessible.name, or (for inputs)
        // placeholder text / a form label.
        struct Kind {
            const char *type;
            bool inputLike;
        };
        for (const Kind &k :
             {Kind{"QQC2.ToolButton", false}, Kind{"QQC2.Button", false}, Kind{"QQC2.TextField", true},
              Kind{"QQC2.TextArea", true}, Kind{"QQC2.ComboBox", true}, Kind{"QQC2.SpinBox", true},
              Kind{"QQC2.Switch", false}, Kind{"QQC2.CheckBox", false}, Kind{"QQC2.RadioButton", false}}) {
            for (const QString &f : qmlFiles()) {
                const QString s = read(f);
                qsizetype pos = 0;
                const QString needle = QString::fromLatin1(k.type) + QStringLiteral(" {");
                while ((pos = s.indexOf(needle, pos)) >= 0) {
                    const QString body = block(s, pos);
                    const bool named = body.contains(QLatin1String("text:")) ||
                                       body.contains(QLatin1String("Accessible.name")) ||
                                       (k.inputLike && (body.contains(QLatin1String("placeholderText")) ||
                                                        body.contains(QLatin1String("FormData.label"))));
                    // A Switch/CheckBox/RadioButton needs its own text too. Buttons with only an icon are the classic
                    // miss.
                    if (!named) {
                        problems << QFileInfo(f).fileName() + QLatin1Char(':') + QString::number(lineOf(s, pos)) +
                                        QStringLiteral(" ") + QString::fromLatin1(k.type) +
                                        QStringLiteral(" has no text or Accessible.name");
                    }
                    pos += needle.size();
                }
            }
        }
        // Custom clickable things must say what they are.
        for (const QString &f : qmlFiles()) {
            const QString s = read(f);
            if ((s.contains(QLatin1String("TapHandler {")) || s.contains(QLatin1String("MouseArea {"))) &&
                !s.contains(QLatin1String("Accessible."))) {
                problems << QFileInfo(f).fileName() +
                                QStringLiteral(": has a TapHandler/MouseArea but no Accessible.* at all");
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(QStringLiteral("controls without an accessible name:\n  ") +
                                                problems.join(QStringLiteral("\n  "))));
    }

    void everyVisibleStringGoesThroughI18n()
    {
        // text: "Literal" and friends. Symbols, numbers and format-only strings are fine; words are not.
        static const QRegularExpression literal(QStringLiteral(
            "\\b(text|title|subtitle|placeholderText|explanation|description|label)\\s*:\\s*\"([^\"]*)\""));
        QStringList problems;
        for (const QString &f : qmlFiles()) {
            const QString s = read(f);
            auto it = literal.globalMatch(s);
            while (it.hasNext()) {
                const auto m = it.next();
                const QString text = m.captured(2);
                if (text.contains(QRegularExpression(QStringLiteral("[A-Za-z]{2,}")))) {
                    problems << QFileInfo(f).fileName() + QLatin1Char(':') +
                                    QString::number(lineOf(s, m.capturedStart())) + QStringLiteral(" ") +
                                    m.captured(1) + QStringLiteral(": \"") + text + QLatin1Char('"');
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(QStringLiteral("user-visible text outside i18n():\n  ") +
                                                problems.join(QStringLiteral("\n  "))));
    }

    void i18nCallsHaveTheirArguments()
    {
        // i18n("…%1…", x): the number of %N placeholders must match the arguments, or the string shows a literal %1.
        static const QRegularExpression call(QStringLiteral("\\bi18n\\(\"((?:[^\"\\\\]|\\\\.)*)\"(?<args>[^;\\n]*)"));
        QStringList problems;
        for (const QString &f : qmlFiles()) {
            const QString s = read(f);
            auto it = call.globalMatch(s);
            while (it.hasNext()) {
                const auto m = it.next();
                QSet<int> nums;
                static const QRegularExpression ph(QStringLiteral("%(\\d)"));
                auto pi = ph.globalMatch(m.captured(1));
                while (pi.hasNext()) {
                    nums.insert(pi.next().captured(1).toInt());
                }
                if (nums.isEmpty()) {
                    continue;
                }
                // Count top-level commas in what follows the string, up to the closing parenthesis of i18n(.
                const QString rest = m.captured(QStringLiteral("args"));
                int depth = 0, commas = 0;
                bool closed = false;
                for (const QChar c : rest) {
                    if (c == QLatin1Char('(') || c == QLatin1Char('[') || c == QLatin1Char('{')) {
                        ++depth;
                    } else if (c == QLatin1Char(')') || c == QLatin1Char(']') || c == QLatin1Char('}')) {
                        if (depth == 0) {
                            closed = true;
                            break;
                        }
                        --depth;
                    } else if (c == QLatin1Char(',') && depth == 0) {
                        ++commas;
                    }
                }
                if (closed && commas < int(nums.size())) {
                    problems << QFileInfo(f).fileName() + QLatin1Char(':') +
                                    QString::number(lineOf(s, m.capturedStart())) + QStringLiteral(" ") +
                                    m.captured(1).left(60);
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(QStringLiteral("i18n strings with missing arguments:\n  ") +
                                                problems.join(QStringLiteral("\n  "))));
    }
};

QTEST_GUILESS_MAIN(UiAuditTest)
#include "tst_uiaudit.moc"

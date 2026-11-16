// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "aur/PkgbuildReview.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>

#include <algorithm>

namespace Wrangler
{
QString dependencyName(const QString &dep)
{
    QString d = dep.section(QLatin1Char(':'), 0, 0).trimmed();
    static const QRegularExpression op(QStringLiteral("[<>=].*$"));
    d.remove(op);
    return d.trimmed();
}

SrcInfo parseSrcInfo(const QString &text)
{
    SrcInfo s;
    bool inBase = false;
    for (const QString &raw : text.split(QLatin1Char('\n'))) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq < 0) {
            continue;
        }
        const QString key = line.left(eq).trimmed(), val = line.mid(eq + 1).trimmed();
        if (key == QLatin1String("pkgbase")) {
            s.pkgbase = val;
            inBase = true;
        } else if (key == QLatin1String("pkgname")) {
            if (s.pkgname.isEmpty()) {
                s.pkgname = val; // the first package of a split recipe
            }
            inBase = false;
        } else if (key == QLatin1String("pkgver")) {
            s.pkgver = val;
        } else if (key == QLatin1String("pkgrel")) {
            s.pkgrel = val;
        } else if (key == QLatin1String("depends") || key.startsWith(QLatin1String("depends_"))) {
            s.depends << val;
        } else if (key == QLatin1String("makedepends") || key.startsWith(QLatin1String("makedepends_"))) {
            s.makeDepends << val;
        } else if (key == QLatin1String("checkdepends") || key.startsWith(QLatin1String("checkdepends_"))) {
            s.checkDepends << val;
        } else if (key == QLatin1String("optdepends") || key.startsWith(QLatin1String("optdepends_"))) {
            s.optDepends << val;
        } else if (key == QLatin1String("source") || key.startsWith(QLatin1String("source_"))) {
            s.sources << val;
        } else if (key.endsWith(QLatin1String("sums")) || key.contains(QLatin1String("sums_"))) {
            s.checksums << val;
        } else if (key == QLatin1String("provides")) {
            s.provides << val;
        } else if (key == QLatin1String("conflicts")) {
            s.conflicts << val;
        } else if (key == QLatin1String("install") && s.installFile.isEmpty()) {
            s.installFile = val;
        }
    }
    Q_UNUSED(inBase)
    return s;
}

namespace
{
struct Rule {
    const char *pattern;
    Finding::Severity severity;
    const char *message;
};

const QList<Rule> &rules()
{
    static const QList<Rule> r{
        {"(curl|wget)[^|\\n]*\\|\\s*(sudo\\s+)?(ba|z|da)?sh\\b", Finding::Danger,
         "Downloads a script and runs it without letting you read it first"},
        {"\\beval\\b", Finding::Warning, "Runs text as code (eval); check what it evaluates"},
        {"base64\\s+(-d|--decode)", Finding::Danger, "Decodes hidden data: legitimate recipes rarely need to"},
        {"\\bsudo\\b|\\bdoas\\b|\\bsu\\s+-", Finding::Danger,
         "Asks for administrator rights inside a build; makepkg never needs that"},
        {"rm\\s+(-[a-zA-Z]*r[a-zA-Z]*f|-[a-zA-Z]*f[a-zA-Z]*r)\\s+(/|~|\\$HOME|\\$\\{HOME\\}|/"
         "(usr|etc|bin|boot|var|home|opt))/?\\*?(\\s|$)",
         Finding::Danger, "Deletes from your home or the whole system"},
        {"chmod\\s+(-R\\s+)?[0-7]*777", Finding::Warning, "Makes files writable by everybody"},
        {"\\.ssh|id_rsa|id_ed25519|\\.gnupg|\\.mozilla|\\.config/(chromium|google-chrome)|keyring|wallet",
         Finding::Danger, "Touches keys, browser profiles or password stores"},
        {"/dev/tcp/|\\bnc\\s+-[a-z]*l|\\bncat\\b|\\bsocat\\b", Finding::Danger,
         "Opens a network connection from a shell"},
        {">\\s*/etc/|>>\\s*/etc/|\\bcp\\b[^\\n]*\\s/(etc|usr|bin|opt)/(?!.*\\$pkgdir)", Finding::Warning,
         "Writes outside the package directory ($pkgdir)"},
        {"\\bsystemctl\\s+(enable|start|--now)", Finding::Warning, "Enables or starts a service while building"},
        {"(pip|pip3)\\s+install|npm\\s+(i|install)\\b|cargo\\s+install|go\\s+install|gem\\s+install", Finding::Note,
         "Fetches more code from the network during the build"},
    };
    return r;
}
} // namespace

QList<Finding> scanPkgbuild(const QString &text, const SrcInfo &info)
{
    QList<Finding> out;
    const QStringList lines = text.split(QLatin1Char('\n'));
    // Built once, thread-safely: plans for several packages are scanned on worker threads at the same time.
    static const QList<QRegularExpression> compiled = [] {
        QList<QRegularExpression> c;
        for (const Rule &r : rules()) {
            c << QRegularExpression(QString::fromLatin1(r.pattern), QRegularExpression::MultilineOption);
        }
        return c;
    }();
    for (qsizetype li = 0; li < lines.size(); ++li) {
        const QString &line = lines.at(li);
        if (line.trimmed().startsWith(QLatin1Char('#'))) {
            continue; // comments run nothing
        }
        for (qsizetype ri = 0; ri < rules().size(); ++ri) {
            if (compiled.at(ri).match(line).hasMatch()) {
                out.append({rules().at(ri).severity, int(li + 1), QObject::tr(rules().at(ri).message),
                            line.trimmed().left(160)});
            }
        }
    }
    // Network use inside the build functions, found by walking function bodies rather than guessing with one regex.
    static const QRegularExpression fn(QStringLiteral("^\\s*(prepare|build|check|package[A-Za-z0-9_-]*)\\s*\\(\\)"));
    static const QRegularExpression net(QStringLiteral("\\b(curl|wget|git\\s+clone|git\\s+pull)\\b"));
    bool inFn = false;
    int depth = 0;
    for (qsizetype li = 0; li < lines.size(); ++li) {
        const QString &line = lines.at(li);
        if (!inFn && fn.match(line).hasMatch()) {
            inFn = true;
            depth = 0;
        }
        if (inFn) {
            if (!line.trimmed().startsWith(QLatin1Char('#')) && net.match(line).hasMatch() &&
                !line.contains(QLatin1String("curl|"))) {
                out.append({Finding::Warning, int(li + 1),
                            QObject::tr("Downloads something while building, beyond the sources it declared"),
                            line.trimmed().left(160)});
            }
            depth += int(line.count(QLatin1Char('{'))) - int(line.count(QLatin1Char('}')));
            if (depth <= 0 && line.contains(QLatin1Char('}'))) {
                inFn = false;
            }
        }
    }
    // Declared sources.
    for (qsizetype i = 0; i < info.sources.size(); ++i) {
        const QString src = info.sources.at(i);
        const QString url = src.contains(QLatin1String("::")) ? src.section(QLatin1String("::"), 1) : src;
        if (url.startsWith(QLatin1String("http://")) || url.startsWith(QLatin1String("git://")) ||
            url.startsWith(QLatin1String("ftp://"))) {
            out.append({Finding::Warning, 0,
                        QObject::tr("A source is fetched without encryption, so it could be swapped on the way"), src});
        }
    }
    const bool allSkip =
        !info.checksums.isEmpty() && std::all_of(info.checksums.cbegin(), info.checksums.cend(),
                                                 [](const QString &c) { return c == QLatin1String("SKIP"); });
    const bool someSkip = std::any_of(info.checksums.cbegin(), info.checksums.cend(),
                                      [](const QString &c) { return c == QLatin1String("SKIP"); });
    if (allSkip) {
        out.append(
            {Finding::Warning, 0, QObject::tr("None of the downloaded sources is checked against a checksum"), {}});
    } else if (someSkip) {
        out.append({Finding::Note,
                    0,
                    QObject::tr("Some sources are not checked against a checksum (fine for git sources)"),
                    {}});
    }
    if (!info.installFile.isEmpty()) {
        out.append(
            {Finding::Warning,
             0,
             QObject::tr("It ships an install script (%1) that runs as root when the package is installed: read it too")
                 .arg(info.installFile),
             {}});
    }
    std::stable_sort(out.begin(), out.end(), [](const Finding &a, const Finding &b) {
        return a.severity != b.severity ? a.severity > b.severity : a.line < b.line;
    });
    return out;
}

QList<Finding> scanInstallScript(const QString &script)
{
    QList<Finding> out;
    static const QRegularExpression risky(
        QStringLiteral("\\b(curl|wget|rm\\s+-rf|chmod|chown|useradd|systemctl|eval|base64|sh\\s+-c)\\b"));
    const QStringList lines = script.split(QLatin1Char('\n'));
    for (qsizetype i = 0; i < lines.size(); ++i) {
        if (!lines.at(i).trimmed().startsWith(QLatin1Char('#')) && risky.match(lines.at(i)).hasMatch()) {
            out.append({Finding::Warning, int(i + 1), QObject::tr("An install script runs this as root"),
                        lines.at(i).trimmed().left(160)});
        }
    }
    return out;
}

QStringList pkgbuildInstallFiles(const QString &pkgbuild, const SrcInfo &info)
{
    // install=foo.install, install="$pkgname.install", install='${pkgbase}.install'; also inside package_x().
    static const QRegularExpression re(QStringLiteral("^\\s*install\\s*=\\s*([\"']?)([^\"'\\s;#)]+)\\1"),
                                       QRegularExpression::MultilineOption);
    const QString pkgname = info.pkgname.isEmpty() ? info.pkgbase : info.pkgname;
    const QString pkgbase = info.pkgbase.isEmpty() ? info.pkgname : info.pkgbase;
    QStringList out;
    for (auto it = re.globalMatch(pkgbuild); it.hasNext();) {
        QString name = it.next().captured(2);
        name.replace(QLatin1String("${pkgname}"), pkgname).replace(QLatin1String("$pkgname"), pkgname);
        name.replace(QLatin1String("${pkgbase}"), pkgbase).replace(QLatin1String("$pkgbase"), pkgbase);
        if (!name.isEmpty() && !out.contains(name)) {
            out << name;
        }
    }
    return out;
}

QStringList localSourceFiles(const SrcInfo &info)
{
    QStringList out;
    for (const QString &src : info.sources) {
        const QString target = src.contains(QLatin1String("::")) ? src.section(QLatin1String("::"), 1) : src;
        if (target.contains(QLatin1String("://")) || target.contains(QLatin1Char('$'))) {
            continue; // a download, or something only the shell can work out
        }
        if (safeRepoFileName(target) && !out.contains(target)) {
            out << target;
        }
    }
    return out;
}

bool safeRepoFileName(const QString &name)
{
    return !name.isEmpty() && name.size() <= 255 && name != QLatin1String(".") && name != QLatin1String("..") &&
           !name.contains(QLatin1Char('/')) && !name.contains(QLatin1Char('\\')) && !name.contains(QChar(0));
}

QString diffText(const QString &before, const QString &after)
{
    if (before == after) {
        return {};
    }
    const QStringList a = before.split(QLatin1Char('\n')), b = after.split(QLatin1Char('\n'));
    const int n = int(a.size()), m = int(b.size());
    // Longest common subsequence over lines; recipes are small, so the quadratic table is fine.
    QList<QList<int>> lcs(n + 1, QList<int>(m + 1, 0));
    for (int i = n - 1; i >= 0; --i) {
        for (int j = m - 1; j >= 0; --j) {
            lcs[i][j] = a.at(i) == b.at(j) ? lcs[i + 1][j + 1] + 1 : std::max(lcs[i + 1][j], lcs[i][j + 1]);
        }
    }
    struct Op {
        QChar kind;
        QString text;
    };
    QList<Op> ops;
    int i = 0, j = 0;
    while (i < n && j < m) {
        if (a.at(i) == b.at(j)) {
            ops.append({QLatin1Char(' '), a.at(i)});
            ++i;
            ++j;
        } else if (lcs[i + 1][j] >= lcs[i][j + 1]) {
            ops.append({QLatin1Char('-'), a.at(i++)});
        } else {
            ops.append({QLatin1Char('+'), b.at(j++)});
        }
    }
    while (i < n) {
        ops.append({QLatin1Char('-'), a.at(i++)});
    }
    while (j < m) {
        ops.append({QLatin1Char('+'), b.at(j++)});
    }
    // Keep changed lines with three lines of context either side; elide long unchanged stretches.
    QList<bool> keep(ops.size(), false);
    for (qsizetype k = 0; k < ops.size(); ++k) {
        if (ops.at(k).kind != QLatin1Char(' ')) {
            for (qsizetype c = std::max<qsizetype>(0, k - 3); c <= std::min<qsizetype>(ops.size() - 1, k + 3); ++c) {
                keep[c] = true;
            }
        }
    }
    QStringList out;
    bool gap = false;
    for (qsizetype k = 0; k < ops.size(); ++k) {
        if (!keep.at(k)) {
            gap = true;
            continue;
        }
        if (gap && !out.isEmpty()) {
            out << QStringLiteral("…");
        }
        gap = false;
        out << QString(ops.at(k).kind) + ops.at(k).text;
    }
    return out.join(QLatin1Char('\n'));
}

bool ReviewStore::validName(const QString &package)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9@_+][A-Za-z0-9@._+-]*$"));
    return !package.isEmpty() && package.size() <= 255 && re.match(package).hasMatch();
}

QMap<QString, QString> ReviewStore::load(const QString &package) const
{
    QMap<QString, QString> files;
    if (!validName(package)) {
        return files;
    }
    const QDir d(m_dir + QLatin1Char('/') + package);
    for (const QString &f : d.entryList(QDir::Files | QDir::Hidden)) { // .SRCINFO is a dot file
        QFile file(d.filePath(f));
        if (file.open(QIODevice::ReadOnly)) {
            files.insert(f, QString::fromUtf8(file.readAll()));
        }
    }
    return files;
}

bool ReviewStore::save(const QString &package, const QMap<QString, QString> &files) const
{
    if (!validName(package)) {
        return false;
    }
    // Written to a hidden folder next to it first and swapped in only when complete, so a failed save keeps the
    // last approved recipe instead of leaving half of each. Package names never start with a dot, so the hidden
    // names cannot clash with a package.
    const QString dir = m_dir + QLatin1Char('/') + package;
    const QString staging = m_dir + QStringLiteral("/.saving-") + package;
    const QString retired = m_dir + QStringLiteral("/.old-") + package;
    QDir(staging).removeRecursively();
    QDir(retired).removeRecursively();
    if (!QDir().mkpath(staging)) {
        return false;
    }
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        // Only plain file names: nothing in a recipe decides where a file lands.
        if (it.key() != QFileInfo(it.key()).fileName() ||
            (it.key().startsWith(QLatin1Char('.')) && it.key() != QLatin1String(".SRCINFO"))) {
            continue;
        }
        QSaveFile f(staging + QLatin1Char('/') + it.key());
        if (!f.open(QIODevice::WriteOnly) || f.write(it.value().toUtf8()) < 0 || !f.commit()) {
            QDir(staging).removeRecursively();
            return false;
        }
    }
    const bool hadOld = QFileInfo(dir).isDir();
    if (hadOld && !QDir().rename(dir, retired)) {
        QDir(staging).removeRecursively();
        return false;
    }
    if (!QDir().rename(staging, dir)) {
        if (hadOld) {
            QDir().rename(retired, dir);
        }
        QDir(staging).removeRecursively();
        return false;
    }
    QDir(retired).removeRecursively();
    return true;
}
} // namespace Wrangler

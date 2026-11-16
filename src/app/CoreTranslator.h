// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <KLocalizedString>

#include <QDir>
#include <QFile>
#include <QHash>
#include <QStandardPaths>
#include <QTranslator>
#include <QtEndian>

// The core library and the controllers use QObject::tr()/tr(), which Qt would send to .qm catalogues. Wrangler
// translates through gettext catalogues (the .po files KI18n installs), so this reads the same "wrangler.mo" files for
// the languages KI18n has chosen. It does its own lookup rather than going through KI18n's translator, because that
// one treats "%1" as one of its own placeholders and would mangle every Qt-style argument.
// The Qt context (the class name) is not a gettext context; only an explicit disambiguation is.
class CoreTranslator : public QTranslator
{
  public:
    // Looks for <dir>/<language>/LC_MESSAGES/<domain>.mo in the standard "locale" folders, for each language in turn;
    // the first language that has a catalogue wins.
    explicit CoreTranslator(QObject *parent = nullptr, const QString &domain = QStringLiteral("wrangler"))
        : QTranslator(parent)
    {
        const QStringList dirs = QStandardPaths::locateAll(QStandardPaths::GenericDataLocation,
                                                           QStringLiteral("locale"), QStandardPaths::LocateDirectory);
        for (const QString &lang : KLocalizedString::languages()) {
            for (const QString &dir : dirs) {
                if (load(dir + QLatin1Char('/') + lang + QStringLiteral("/LC_MESSAGES/") + domain +
                         QStringLiteral(".mo"))) {
                    return;
                }
            }
        }
    }

    bool isEmpty() const override { return m_messages.isEmpty(); }

    QString translate(const char *, const char *sourceText, const char *disambiguation = nullptr,
                      int = -1) const override
    {
        QByteArray key;
        if (disambiguation && *disambiguation) {
            key = QByteArray(disambiguation) + '\x04';
        }
        key += sourceText;
        const auto it = m_messages.constFind(key);
        return it == m_messages.constEnd() ? QString() : QString::fromUtf8(it.value());
    }

  private:
    static quint32 u32(const QByteArray &d, qsizetype off, bool swap)
    {
        if (off < 0 || off + 4 > d.size()) {
            return 0;
        }
        quint32 v;
        memcpy(&v, d.constData() + off, 4);
        return swap ? qbswap(v) : v;
    }

    bool load(const QString &path)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            return false;
        }
        const QByteArray d = f.readAll();
        if (d.size() < 28) {
            return false;
        }
        quint32 magic;
        memcpy(&magic, d.constData(), 4);
        const bool swap = magic == 0xde120495;
        if (magic != 0x950412de && !swap) {
            return false;
        }
        const quint32 n = u32(d, 8, swap), origTable = u32(d, 12, swap), transTable = u32(d, 16, swap);
        for (quint32 i = 0; i < n && i < 200000; ++i) {
            const quint32 ol = u32(d, origTable + i * 8, swap), oo = u32(d, origTable + i * 8 + 4, swap);
            const quint32 tl = u32(d, transTable + i * 8, swap), to = u32(d, transTable + i * 8 + 4, swap);
            if (qsizetype(oo) + ol > d.size() || qsizetype(to) + tl > d.size() || ol == 0 || tl == 0) {
                continue; // the header entry, or a damaged one
            }
            QByteArray orig = d.mid(oo, ol), trans = d.mid(to, tl);
            // Plural entries hold "singular\0plural"; the singular form is the key, the first translation the text.
            orig = orig.left(orig.indexOf('\0') < 0 ? orig.size() : orig.indexOf('\0'));
            trans = trans.left(trans.indexOf('\0') < 0 ? trans.size() : trans.indexOf('\0'));
            if (!trans.isEmpty()) {
                m_messages.insert(orig, trans);
            }
        }
        return !m_messages.isEmpty();
    }

    QHash<QByteArray, QByteArray> m_messages;
};

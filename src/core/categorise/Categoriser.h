// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "model/Item.h"

#include <QHash>
#include <QJsonObject>
#include <QString>

namespace Wrangler
{
// Rules run in order; the first confident match wins and records why in Item::categoryReason.
//  1. user override  2. AppStream  3. owned .desktop file  4. packaging signals  5. categories.yaml  6. Uncategorised
class Categoriser
{
  public:
    struct Options {
        QString overridesFile; // INI file, default ~/.config/wrangler/settings.ini ([Overrides])
        bool useAppStream = true;
        QString rulesResource = QStringLiteral(":/wrangler/categories.yaml");
    };

    Categoriser();
    explicit Categoriser(const Options &options);

    void apply(Inventory &inventory) const;

    // User overrides live in an INI file ([Overrides]); the app writes them, nothing else ever does.
    static QString defaultOverridesFile();
    static bool writeOverride(const QString &file, const ItemRef &ref, Kind kind, const QString &category);
    static bool removeOverride(const QString &file, const ItemRef &ref);
    static QStringList taxonomy(); // the UI's top-level categories, for pickers
    static QString kindKey(Kind kind);
    static Kind kindFromKey(const QString &key, Kind fallback = Kind::Data);

    static QString uiCategoryForFreedesktop(const QStringList &categories);
    static QString overrideKey(const ItemRef &ref);

    // Exposed for tests.
    void classify(Item &item) const;

  private:
    struct AppStreamHit {
        Kind kind = Kind::Data;
        QStringList categories;
        QString id;
    };
    Options m_opt;
    QJsonObject m_rules;
    QHash<QString, AppStreamHit> m_appStreamByPkg;
    QHash<QString, AppStreamHit> m_appStreamById;
    QHash<QString, QString> m_overrides; // key -> "Kind;Category"

    void loadAppStream();
    void loadOverrides();
};
} // namespace Wrangler

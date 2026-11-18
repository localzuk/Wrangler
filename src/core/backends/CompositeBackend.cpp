// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backends/CompositeBackend.h"

#include "graph/AppEntities.h"

#include <QCoreApplication>
#include <QFuture>
#include <QHash>
#include <QtConcurrent>

namespace Wrangler
{
CompositeBackend::CompositeBackend(QObject *parent) : Backend(parent) {}

void CompositeBackend::addBackend(Backend *backend)
{
    backend->setParent(this);
    m_backends << backend;
    connect(backend, &Backend::changed, this, &Backend::changed);
}

void CompositeBackend::setCategoriser(const Categoriser::Options &options)
{
    m_catOptions = options;
    m_haveCatOptions = true;
}

Backend *CompositeBackend::backendFor(Source s) const
{
    // Foreign pacman packages (Source::Aur) come from the native backend.
    const Source want = s == Source::Aur ? Source::Native : s;
    for (Backend *b : m_backends) {
        if (b->source() == want) {
            return b;
        }
    }
    return nullptr;
}

QFuture<Inventory> CompositeBackend::loadInstalled()
{
    QList<QFuture<Inventory>> futures;
    for (Backend *b : std::as_const(m_backends)) {
        futures << b->loadInstalled();
    }
    const Categoriser::Options opts = m_catOptions;
    const bool haveOpts = m_haveCatOptions;

    return QtFuture::whenAll(futures.begin(), futures.end())
        .then(QtFuture::Launch::Async, [opts, haveOpts](QList<QFuture<Inventory>> done) {
            Inventory all;
            for (QFuture<Inventory> &f : done) {
                if (f.isValid() && f.resultCount() > 0) {
                    const Inventory part = f.result();
                    all.items += part.items;
                    all.edges += part.edges;
                }
            }
            const Categoriser cat = haveOpts ? Categoriser(opts) : Categoriser();
            cat.apply(all);

            // Cross-source duplicates: the same app installed from two or more sources.
            QHash<ItemRef, int> rows;
            for (int i = 0; i < all.items.size(); ++i) {
                rows.insert(all.items.at(i).ref, i);
            }
            for (const AppEntity &e : crossSourceDuplicates(all.items)) {
                for (const ItemRef &m : e.members) {
                    Item &it = all.items[rows.value(m)];
                    QStringList others;
                    for (const ItemRef &o : e.members) {
                        if (o != m) {
                            it.duplicateOthers << o;
                            const QString n = sourceName(o.source);
                            if (!others.contains(n)) {
                                others << n;
                            }
                        }
                    }
                    it.duplicate = true;
                    it.duplicateNote = QCoreApplication::translate(
                                           "CompositeBackend",
                                           "Also installed from %1. To clear this, keep the copy you prefer and remove the others.")
                                           .arg(others.join(QStringLiteral(", ")));
                }
            }
            return all;
        });
}

QFuture<QList<CatalogEntry>> CompositeBackend::loadCatalog()
{
    return QtFuture::makeReadyValueFuture(QList<CatalogEntry>{});
}

QFuture<InstallPlan> CompositeBackend::planInstall(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toInstall = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> CompositeBackend::planRemove(const QList<ItemRef> &refs, RemoveMode)
{
    InstallPlan p;
    p.toRemove = refs;
    return QtFuture::makeReadyValueFuture(p);
}

QFuture<InstallPlan> CompositeBackend::planUpdate(const QList<ItemRef> &refs)
{
    InstallPlan p;
    p.toUpgrade = refs;
    return QtFuture::makeReadyValueFuture(p);
}

Job *CompositeBackend::execute(const InstallPlan &)
{
    return nullptr;
}

QStringList CompositeBackend::files(const Item &item) const
{
    Backend *b = backendFor(item.ref.source);
    return b ? b->files(item) : QStringList{};
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QList>
#include <QString>
#include <QVariantMap>

namespace AppStream
{
class Component;
}

namespace Wrangler
{
// One screenshot from AppStream: a small image for the gallery and the full one for enlarging. Both are web addresses
// (Flathub's and the Arch catalogue's media servers); nothing is fetched unless the user allows screenshots.
struct AppScreenshot {
    QString thumbnail;
    QString image;
    QString caption;
    bool operator==(const AppScreenshot &) const = default;
};

// A link the app's AppStream data gives: kind is AppStream's own name for it ("homepage", "bugtracker", "faq", "help",
// "donation", "translate", "contact", "vcs-browser", "contribute").
struct AppLink {
    QString kind;
    QString url;
    bool operator==(const AppLink &) const = default;
};

// What a detail page shows beyond the one-line summary, like Discover: the long description, screenshots, links and
// who makes it. Read from AppStream when the catalogue is built and kept in its index.
struct AppDetails {
    QString appstreamId;
    bool flatpak = false; // from Flathub's data rather than the distribution's catalogue
    QString description;  // AppStream description markup, as given (see appStreamDescriptionToRichText)
    QString developer;
    QList<AppScreenshot> screenshots;
    QList<AppLink> links;

    bool isEmpty() const { return description.isEmpty() && screenshots.isEmpty() && links.isEmpty(); }
    QString screenshotsJson() const;
    QString linksJson() const;
    static QList<AppScreenshot> screenshotsFromJson(const QString &json);
    static QList<AppLink> linksFromJson(const QString &json);
    // For QML: {found, appstreamId, description (rich text), developer, screenshots: [{thumbnail, image, caption}],
    // links: [{kind, url, label, icon}]}. Links come in a fixed, useful order: homepage first.
    QVariantMap toVariant() const;
};

// AppStream's description markup (<p>, <ul>, <ol>, <li>, <em>, <code>) as rich text a QML Text can show. Every other
// tag is dropped and all text is escaped, so a catalogue entry cannot inject links, images or styles.
QString appStreamDescriptionToRichText(const QString &markup);

// The label and Breeze icon for a link kind ("homepage" -> "Homepage", "internet-services").
QString appLinkLabel(const QString &kind);
QString appLinkIcon(const QString &kind);
QStringList appLinkKinds(); // in the order a page lists them

// From an AppStream component (the catalogue build) or from metainfo XML (tests and the fake backend).
AppDetails appDetailsFromComponent(const AppStream::Component &component);
AppDetails appDetailsFromMetainfo(const QString &xml);
} // namespace Wrangler

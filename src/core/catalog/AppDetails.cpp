// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/AppDetails.h"

#include <AppStreamQt/component.h>
#include <AppStreamQt/developer.h>
#include <AppStreamQt/image.h>
#include <AppStreamQt/metadata.h>
#include <AppStreamQt/screenshot.h>

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QXmlStreamReader>

namespace Wrangler
{
namespace
{
struct LinkKind {
    const char *kind;
    AppStream::Component::UrlKind as;
    const char *label;
    const char *icon;
};

// The order a page lists them in: where the app lives first, then help, then ways to take part.
const LinkKind kLinks[] = {
    {"homepage", AppStream::Component::UrlKindHomepage, QT_TRANSLATE_NOOP("AppDetails", "Homepage"),
     "internet-services"},
    {"help", AppStream::Component::UrlKindHelp, QT_TRANSLATE_NOOP("AppDetails", "Documentation"), "help-contents"},
    {"faq", AppStream::Component::UrlKindFaq, QT_TRANSLATE_NOOP("AppDetails", "Questions and answers"),
     "dialog-question"},
    {"bugtracker", AppStream::Component::UrlKindBugtracker, QT_TRANSLATE_NOOP("AppDetails", "Report a problem"),
     "tools-report-bug"},
    {"contact", AppStream::Component::UrlKindContact, QT_TRANSLATE_NOOP("AppDetails", "Contact"), "mail-message"},
    {"vcs-browser", AppStream::Component::UrlKindVcsBrowser, QT_TRANSLATE_NOOP("AppDetails", "Source code"),
     "code-context"},
    {"contribute", AppStream::Component::UrlKindContribute, QT_TRANSLATE_NOOP("AppDetails", "Get involved"),
     "system-users"},
    {"translate", AppStream::Component::UrlKindTranslate, QT_TRANSLATE_NOOP("AppDetails", "Help translate"),
     "preferences-desktop-locale"},
    {"donation", AppStream::Component::UrlKindDonation, QT_TRANSLATE_NOOP("AppDetails", "Donate"), "help-donate"},
};

const LinkKind *linkKind(const QString &kind)
{
    for (const LinkKind &l : kLinks) {
        if (kind == QLatin1String(l.kind)) {
            return &l;
        }
    }
    return nullptr;
}

bool webAddress(const QString &url)
{
    return url.startsWith(QLatin1String("https://")) || url.startsWith(QLatin1String("http://"));
}
} // namespace

QStringList appLinkKinds()
{
    QStringList out;
    for (const LinkKind &l : kLinks) {
        out << QString::fromLatin1(l.kind);
    }
    return out;
}

QString appLinkLabel(const QString &kind)
{
    const LinkKind *l = linkKind(kind);
    return l ? QCoreApplication::translate("AppDetails", l->label) : kind;
}

QString appLinkIcon(const QString &kind)
{
    const LinkKind *l = linkKind(kind);
    return l ? QString::fromLatin1(l->icon) : QStringLiteral("internet-services");
}

QString AppDetails::screenshotsJson() const
{
    QJsonArray a;
    for (const AppScreenshot &s : screenshots) {
        a.append(QJsonObject{
            {QStringLiteral("t"), s.thumbnail}, {QStringLiteral("i"), s.image}, {QStringLiteral("c"), s.caption}});
    }
    return a.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact));
}

QString AppDetails::linksJson() const
{
    QJsonArray a;
    for (const AppLink &l : links) {
        a.append(QJsonObject{{QStringLiteral("k"), l.kind}, {QStringLiteral("u"), l.url}});
    }
    return a.isEmpty() ? QString() : QString::fromUtf8(QJsonDocument(a).toJson(QJsonDocument::Compact));
}

QList<AppScreenshot> AppDetails::screenshotsFromJson(const QString &json)
{
    QList<AppScreenshot> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json.toUtf8()).array()) {
        const QJsonObject o = v.toObject();
        out.append({o.value(QStringLiteral("t")).toString(), o.value(QStringLiteral("i")).toString(),
                    o.value(QStringLiteral("c")).toString()});
    }
    return out;
}

QList<AppLink> AppDetails::linksFromJson(const QString &json)
{
    QList<AppLink> out;
    for (const QJsonValue &v : QJsonDocument::fromJson(json.toUtf8()).array()) {
        const QJsonObject o = v.toObject();
        out.append({o.value(QStringLiteral("k")).toString(), o.value(QStringLiteral("u")).toString()});
    }
    return out;
}

QVariantMap AppDetails::toVariant() const
{
    QVariantList shots;
    for (const AppScreenshot &s : screenshots) {
        shots.append(QVariantMap{{QStringLiteral("thumbnail"), s.thumbnail},
                                 {QStringLiteral("image"), s.image},
                                 {QStringLiteral("caption"), s.caption}});
    }
    QVariantList linkList;
    for (const QString &kind : appLinkKinds()) {
        for (const AppLink &l : links) {
            if (l.kind == kind) {
                linkList.append(QVariantMap{{QStringLiteral("kind"), l.kind},
                                            {QStringLiteral("url"), l.url},
                                            {QStringLiteral("label"), appLinkLabel(l.kind)},
                                            {QStringLiteral("icon"), appLinkIcon(l.kind)}});
                break;
            }
        }
    }
    return {{QStringLiteral("found"), !isEmpty()},
            {QStringLiteral("appstreamId"), appstreamId},
            {QStringLiteral("description"), appStreamDescriptionToRichText(description)},
            {QStringLiteral("developer"), developer},
            {QStringLiteral("screenshots"), shots},
            {QStringLiteral("links"), linkList}};
}

QString appStreamDescriptionToRichText(const QString &markup)
{
    if (markup.trimmed().isEmpty()) {
        return {};
    }
    // Kept: paragraphs, lists and inline emphasis or code. Anything else is dropped, its text kept (escaped).
    static const QSet<QString> blocks{QStringLiteral("p"), QStringLiteral("ul"), QStringLiteral("ol"),
                                      QStringLiteral("li")};
    static const QSet<QString> inlines{QStringLiteral("em"), QStringLiteral("code")};
    QXmlStreamReader xml(QStringLiteral("<root>") + markup + QStringLiteral("</root>"));
    QString out;
    bool any = false;
    while (!xml.atEnd()) {
        switch (xml.readNext()) {
        case QXmlStreamReader::StartElement: {
            const QString n = xml.name().toString();
            if (blocks.contains(n)) {
                out += QLatin1Char('<') + n + QLatin1Char('>');
            } else if (n == QLatin1String("em")) {
                out += QStringLiteral("<i>");
            } else if (n == QLatin1String("code")) {
                out += QStringLiteral("<code>");
            }
            break;
        }
        case QXmlStreamReader::EndElement: {
            const QString n = xml.name().toString();
            if (blocks.contains(n)) {
                out += QStringLiteral("</") + n + QLatin1Char('>');
            } else if (n == QLatin1String("em")) {
                out += QStringLiteral("</i>");
            } else if (inlines.contains(n)) {
                out += QStringLiteral("</code>");
            }
            break;
        }
        case QXmlStreamReader::Characters: {
            const QString t = xml.text().toString();
            if (!xml.isWhitespace()) {
                any = true;
            }
            // Line breaks inside the XML are layout, not text.
            out += t.simplified().isEmpty() && xml.isWhitespace() ? QString() : t.toHtmlEscaped();
            break;
        }
        default:
            break;
        }
    }
    if (xml.hasError()) {
        // Not markup after all (some catalogues carry plain text): one escaped paragraph per blank-line block.
        QString plain;
        for (const QString &para : markup.split(QStringLiteral("\n\n"), Qt::SkipEmptyParts)) {
            plain += QStringLiteral("<p>") + para.trimmed().toHtmlEscaped() + QStringLiteral("</p>");
        }
        return plain;
    }
    if (!any) {
        return {};
    }
    // A description that is bare text, with no paragraph around it, still reads as one.
    if (!out.trimmed().startsWith(QLatin1Char('<'))) {
        out = QStringLiteral("<p>") + out.trimmed() + QStringLiteral("</p>");
    }
    return out;
}

AppDetails appDetailsFromComponent(const AppStream::Component &c)
{
    AppDetails d;
    d.appstreamId = c.id();
    if (d.appstreamId.endsWith(QLatin1String(".desktop"))) {
        d.appstreamId.chop(8);
    }
    d.description = c.description();
    d.developer = c.developer().name();
    for (const AppStream::Screenshot &s : c.screenshotsAll()) {
        if (s.mediaKind() != AppStream::Screenshot::MediaKindImage) {
            continue;
        }
        // The source image to enlarge; for the gallery the smallest thumbnail that is still at least 300 px wide.
        QString source, thumb;
        uint thumbWidth = 0;
        for (const AppStream::Image &img : s.images()) {
            const QString url = img.url().toString();
            if (!webAddress(url) && !img.url().isLocalFile()) {
                continue;
            }
            if (img.kind() == AppStream::Image::KindSource) {
                source = url;
            } else if (img.kind() == AppStream::Image::KindThumbnail) {
                const uint w = img.width();
                const bool better = thumb.isEmpty() || (w >= 300 && (thumbWidth < 300 || w < thumbWidth)) ||
                                    (thumbWidth < 300 && w > thumbWidth);
                if (better) {
                    thumb = url;
                    thumbWidth = w;
                }
            }
        }
        if (source.isEmpty()) {
            source = thumb;
        }
        if (source.isEmpty()) {
            continue;
        }
        d.screenshots.append({thumb.isEmpty() ? source : thumb, source, s.caption()});
    }
    for (const LinkKind &l : kLinks) {
        const QString url = c.url(l.as).toString();
        if (webAddress(url)) {
            d.links.append({QString::fromLatin1(l.kind), url});
        }
    }
    return d;
}

AppDetails appDetailsFromMetainfo(const QString &xml)
{
    AppStream::Metadata metadata;
    if (metadata.parse(xml, AppStream::Metadata::FormatKindXml) != AppStream::Metadata::MetadataErrorNoError) {
        return {};
    }
    return appDetailsFromComponent(metadata.component());
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "catalog/CatalogCategories.h"

#include <QCoreApplication>

namespace Wrangler
{
const QList<BrowseCategory> &browseCategories()
{
    static const QList<BrowseCategory> list = {
        {QStringLiteral("internet"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Internet")),
         QStringLiteral("applications-internet"),
         {QStringLiteral("Network"), QStringLiteral("WebBrowser"), QStringLiteral("Email"), QStringLiteral("Chat"),
          QStringLiteral("InstantMessaging"), QStringLiteral("IRCClient"), QStringLiteral("FileTransfer"),
          QStringLiteral("P2P"), QStringLiteral("Feed"), QStringLiteral("News"), QStringLiteral("RemoteAccess"),
          QStringLiteral("VideoConference"), QStringLiteral("Telephony")}},
        {QStringLiteral("office"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Office")),
         QStringLiteral("applications-office"),
         {QStringLiteral("Office"), QStringLiteral("WordProcessor"), QStringLiteral("Spreadsheet"),
          QStringLiteral("Presentation"), QStringLiteral("Calendar"), QStringLiteral("ContactManagement"),
          QStringLiteral("Finance"), QStringLiteral("Publishing"), QStringLiteral("ProjectManagement"),
          QStringLiteral("Dictionary")}},
        {QStringLiteral("audio-video"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Audio & Video")),
         QStringLiteral("applications-multimedia"),
         {QStringLiteral("AudioVideo"), QStringLiteral("Audio"), QStringLiteral("Video"), QStringLiteral("Music"),
          QStringLiteral("Player"), QStringLiteral("Recorder"), QStringLiteral("AudioVideoEditing"),
          QStringLiteral("Mixer"), QStringLiteral("Sequencer"), QStringLiteral("TV"), QStringLiteral("Midi")}},
        {QStringLiteral("graphics"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Graphics")),
         QStringLiteral("applications-graphics"),
         {QStringLiteral("Graphics"), QStringLiteral("2DGraphics"), QStringLiteral("3DGraphics"),
          QStringLiteral("RasterGraphics"), QStringLiteral("VectorGraphics"), QStringLiteral("Photography"),
          QStringLiteral("Scanning"), QStringLiteral("OCR"), QStringLiteral("Viewer")}},
        {QStringLiteral("games"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Games")),
         QStringLiteral("applications-games"),
         {QStringLiteral("Game"), QStringLiteral("ActionGame"), QStringLiteral("AdventureGame"),
          QStringLiteral("ArcadeGame"), QStringLiteral("BoardGame"), QStringLiteral("BlocksGame"),
          QStringLiteral("CardGame"), QStringLiteral("LogicGame"), QStringLiteral("RolePlaying"),
          QStringLiteral("Shooter"), QStringLiteral("Simulation"), QStringLiteral("SportsGame"),
          QStringLiteral("StrategyGame"), QStringLiteral("Emulator")}},
        {QStringLiteral("development"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Development")),
         QStringLiteral("applications-development"),
         {QStringLiteral("Development"), QStringLiteral("IDE"), QStringLiteral("Debugger"),
          QStringLiteral("RevisionControl"), QStringLiteral("WebDevelopment"), QStringLiteral("GUIDesigner"),
          QStringLiteral("Profiling"), QStringLiteral("Building"), QStringLiteral("Translation")}},
        {QStringLiteral("education"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Education")),
         QStringLiteral("applications-education"),
         {QStringLiteral("Education"), QStringLiteral("Languages"), QStringLiteral("Literature"), QStringLiteral("Art"),
          QStringLiteral("Construction"), QStringLiteral("ArtificialIntelligence")}},
        {QStringLiteral("science"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Science")),
         QStringLiteral("applications-science"),
         {QStringLiteral("Science"), QStringLiteral("Astronomy"), QStringLiteral("Biology"),
          QStringLiteral("Chemistry"), QStringLiteral("Geography"), QStringLiteral("Geoscience"),
          QStringLiteral("Math"), QStringLiteral("NumericalAnalysis"), QStringLiteral("Physics"),
          QStringLiteral("DataVisualization"), QStringLiteral("Electronics"), QStringLiteral("Engineering")}},
        {QStringLiteral("system"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "System")),
         QStringLiteral("applications-system"),
         {QStringLiteral("System"), QStringLiteral("Settings"), QStringLiteral("Monitor"),
          QStringLiteral("PackageManager"), QStringLiteral("Security"), QStringLiteral("TerminalEmulator"),
          QStringLiteral("FileManager"), QStringLiteral("Filesystem"), QStringLiteral("HardwareSettings")}},
        {QStringLiteral("utilities"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Utilities")),
         QStringLiteral("applications-utilities"),
         {QStringLiteral("Utility"), QStringLiteral("Accessibility"), QStringLiteral("Archiving"),
          QStringLiteral("Calculator"), QStringLiteral("Clock"), QStringLiteral("TextEditor"),
          QStringLiteral("TextTools"), QStringLiteral("Compression"), QStringLiteral("Maps")}},
        // Everything that none of the above claims: command-line tools, libraries, drivers and other packages that
        // carry no category. Its `raw` is empty on purpose; the catalogue treats it as "not in any other category".
        {QStringLiteral("other"),
         QString::fromUtf8(QT_TRANSLATE_NOOP("BrowseCategory", "Packages & libraries")),
         QStringLiteral("package-x-generic"),
         {}},
    };
    return list;
}

QStringList allBrowseCategoryTags()
{
    QStringList all;
    for (const BrowseCategory &c : browseCategories()) {
        all << c.raw;
    }
    return all;
}

const BrowseCategory *browseCategory(const QString &key)
{
    for (const BrowseCategory &c : browseCategories()) {
        if (c.key == key) {
            return &c;
        }
    }
    return nullptr;
}
} // namespace Wrangler

// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "model/SourceColors.h"

#include <QTest>

using namespace Wrangler;

class SourceColorsTest : public QObject
{
    Q_OBJECT
  private Q_SLOTS:
    void badgesAreReadableWithWhiteText()
    {
        for (int s = -1; s <= 5; ++s) {
            QVERIFY2(
                contrastRatio(sourceColor(s), Qt::white) >= 4.5,
                qPrintable(
                    QStringLiteral("source %1 has contrast %2").arg(s).arg(contrastRatio(sourceColor(s), Qt::white))));
        }
        for (const QColor &c : {statusAddedColor(), statusUpgradedColor(), statusRemovedColor()}) {
            QVERIFY(contrastRatio(c, Qt::white) >= 4.5);
        }
    }
    void sourcesAreDistinguishable()
    {
        for (int a = 0; a < 5; ++a) {
            for (int b = a + 1; b < 5; ++b) {
                QVERIFY(sourceColor(a) != sourceColor(b));
            }
        }
    }
    void ratioMatchesKnownValues()
    {
        QVERIFY(qAbs(contrastRatio(Qt::black, Qt::white) - 21.0) < 0.01);
        QVERIFY(qAbs(contrastRatio(Qt::white, Qt::white) - 1.0) < 0.001);
    }
};

QTEST_APPLESS_MAIN(SourceColorsTest)
#include "tst_sourcecolors.moc"

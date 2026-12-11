// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Correct a wrong match: split one source's entry off a card, or put two cards together. The change is made on this
// computer at once; reporting it as well opens a GitHub issue in the browser, filled in with the entries involved, so
// the curated lists can fix it for everyone. Nothing is sent until the user submits that issue themselves.
Kirigami.Dialog {
    id: dialog

    required property QtObject installer
    property string mode: "notSame" // or "same"
    property var app: null          // the card (notSame), or the first card (same)
    property var member: null       // notSame: the source entry that is another app
    property var other: null        // same: the second card
    signal applied()

    function openNotSame(appMap, memberMap) {
        mode = "notSame"; app = appMap; member = memberMap; other = null;
        reportBox.checked = true;
        open();
    }
    function openSame(appMap, otherMap) {
        mode = "same"; app = appMap; other = otherMap; member = null;
        reportBox.checked = true;
        open();
    }

    title: mode === "same" ? i18n("The same app?") : i18n("Not the same app?")
    standardButtons: Kirigami.Dialog.Cancel
    preferredWidth: Kirigami.Units.gridUnit * 26

    customFooterActions: [
        Kirigami.Action {
            text: dialog.mode === "same" ? i18n("Put them on one card") : i18n("Show it separately")
            icon.name: dialog.mode === "same" ? "merge" : "edit-cut"
            onTriggered: {
                // The link is built first: correcting the match searches again, and the cards it names are gone.
                const url = !reportBox.checked ? ""
                    : dialog.mode === "same" ? dialog.installer.sameAppReportUrl(dialog.app.key, dialog.other.key)
                                             : dialog.installer.notSameReportUrl(dialog.member.key, dialog.app.key);
                if (dialog.mode === "same") dialog.installer.mergeApps(dialog.app.key, dialog.other.key);
                else dialog.installer.splitMember(dialog.member.key);
                if (url !== "") Qt.openUrlExternally(url);
                dialog.close();
                dialog.applied();
            }
        }
    ]

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing
        QQC2.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: !dialog.app ? ""
                : dialog.mode === "same"
                    ? i18n("“%1” and “%2” will be shown as one app, with every source on one card. This changes it on this computer.",
                           dialog.app.name, dialog.other ? dialog.other.name : "")
                    : i18n("“%1” from %2 was put on the card for “%3”. It will be shown as a result of its own. This changes it on this computer.",
                           dialog.member ? dialog.member.name : "", dialog.member ? dialog.member.sourceName : "", dialog.app.name)
        }
        QQC2.CheckBox {
            id: reportBox
            Layout.fillWidth: true
            text: i18n("Also report it, so Wrangler gets it right for everyone")
        }
        QQC2.Label {
            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.gridUnit
            visible: reportBox.checked
            wrapMode: Text.Wrap
            opacity: 0.7
            font: Kirigami.Theme.smallFont
            text: i18n("Opens a new GitHub issue in your browser, filled in with each entry's source, package, version, AppStream id and homepage, and Wrangler's version, with room for your comment. Nothing is sent until you submit it there.")
        }
    }
}

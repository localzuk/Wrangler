// SPDX-FileCopyrightText: 2026 Tony Ayre <me@tonyayre.net>
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Follows one running task: its live output, then whether it worked. It stands in for whatever page the task was
// started from, which may no longer exist once the task is done (a removed app's detail page, say).
Kirigami.Page {
    id: page

    required property QtObject jobs
    required property int jobId

    signal done()
    signal openActivity()

    property var j: jobs.job(jobId)
    readonly property bool active: j.active === true
    readonly property bool failed: j.state === 3
    readonly property bool cancelled: j.state === 4
    readonly property bool succeeded: j.state === 2

    title: j.title ?? i18n("Task")

    Connections {
        target: page.jobs
        function onJobChanged(id) { if (id === page.jobId) page.j = page.jobs.job(id); }
    }

    actions: [
        Kirigami.Action {
            text: i18n("Cancel")
            icon.name: "dialog-cancel"
            visible: page.active
            onTriggered: page.jobs.cancel(page.jobId)
        }
    ]

    ColumnLayout {
        anchors.fill: parent
        spacing: Kirigami.Units.largeSpacing

        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.active
            type: Kirigami.MessageType.Information
            text: (page.j.state === 0 ? i18n("Waiting for another task to finish…") : i18n("Working… this can take a while. You can leave this page; the task carries on and stays in Activity."))
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.succeeded
            type: Kirigami.MessageType.Positive
            text: i18n("Finished successfully.") + (page.j.summary ? "  " + page.j.summary : "")
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.failed
            type: Kirigami.MessageType.Error
            text: i18n("It did not work.") + (page.j.summary ? "  " + page.j.summary : "") + "  " + i18n("The output below shows why.")
        }
        Kirigami.InlineMessage {
            Layout.fillWidth: true
            visible: page.cancelled
            type: Kirigami.MessageType.Warning
            text: i18n("Cancelled.") + (page.j.summary ? "  " + page.j.summary : "")
        }

        QQC2.ProgressBar {
            Layout.fillWidth: true
            visible: page.j.state === 1
            from: 0
            to: 100
            value: page.j.progress ?? 0
            indeterminate: (page.j.progress ?? 0) <= 0
        }

        QQC2.ScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            QQC2.TextArea {
                id: output
                readOnly: true
                text: page.j.log ?? ""
                font.family: "monospace"
                wrapMode: Text.WrapAnywhere
                onTextChanged: if (page.active) Qt.callLater(() => { scroll.QQC2.ScrollBar.vertical.position = 1.0 - scroll.QQC2.ScrollBar.vertical.size; })
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Item { Layout.fillWidth: true }
            QQC2.Button {
                text: i18n("All activity")
                icon.name: "view-history"
                onClicked: page.openActivity()
            }
            QQC2.Button {
                text: page.active ? i18n("Hide") : i18n("Done")
                icon.name: "dialog-ok"
                highlighted: !page.active
                onClicked: page.done()
            }
        }
    }
}

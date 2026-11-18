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

    // What the job says it is doing right now: a phase, bytes so far, speed, step n of m.
    readonly property var st: j.status ?? ({})
    readonly property real totalBytes: st.total ?? -1
    readonly property real doneBytes: st.done ?? -1
    readonly property real rate: st.rate ?? 0
    readonly property int percent: st.percent ?? -1
    // The bar fills when the job knows how far it has got; otherwise it just moves, and the text says what is happening.
    readonly property int barValue: percent >= 0 ? percent : ((j.progress ?? 0) > 0 ? j.progress : -1)
    property real nowMs: Date.now()
    readonly property real elapsedSeconds: j.startedMs > 0 ? Math.max(0, (nowMs - j.startedMs) / 1000) : 0
    function size(b) { return Qt.locale().formattedDataSize(b); }
    function duration(seconds) {
        const s = Math.round(seconds);
        if (s < 60) return i18np("%1 second", "%1 seconds", s);
        const m = Math.floor(s / 60);
        if (m < 60) return i18n("%1 min %2 s", m, s % 60);
        return i18n("%1 h %2 min", Math.floor(m / 60), m % 60);
    }
    readonly property string detail: {
        if (totalBytes > 0 && doneBytes >= 0) {
            let t = i18n("%1 of %2 (%3%)", size(doneBytes), size(totalBytes), percent);
            if (rate > 1) {
                t += " · " + i18n("%1/s", size(rate));
                t += " · " + i18n("about %1 left", duration((totalBytes - doneBytes) / rate + 1));
            }
            return t;
        }
        if ((st.steps ?? 0) > 0) return i18n("Step %1 of %2", st.step, st.steps);
        return "";
    }
    Timer { interval: 1000; running: page.active; repeat: true; onTriggered: page.nowMs = Date.now() }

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

        ColumnLayout {
            Layout.fillWidth: true
            visible: page.j.state === 1
            spacing: Kirigami.Units.smallSpacing
            QQC2.Label {
                Layout.fillWidth: true
                visible: text.length > 0
                text: page.st.text ?? ""
                elide: Text.ElideMiddle
                font.bold: true
            }
            QQC2.ProgressBar {
                Layout.fillWidth: true
                from: 0
                to: 100
                value: Math.max(0, page.barValue)
                indeterminate: page.barValue < 0
            }
            RowLayout {
                Layout.fillWidth: true
                QQC2.Label { Layout.fillWidth: true; text: page.detail; opacity: 0.8; elide: Text.ElideRight }
                QQC2.Label { text: i18n("Running for %1", page.duration(page.elapsedSeconds)); opacity: 0.6; font: Kirigami.Theme.smallFont }
            }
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

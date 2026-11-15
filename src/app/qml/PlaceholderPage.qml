import QtQuick
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: root
    property string iconName
    property string explanation

    Kirigami.PlaceholderMessage {
        anchors.centerIn: parent
        width: parent.width - Kirigami.Units.gridUnit * 4
        icon.name: iconName
        text: i18n("Nothing here yet")
        explanation: root.explanation
    }
}

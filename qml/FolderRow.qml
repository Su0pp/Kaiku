import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A folder in the folder view of the library.
Item {
    id: root

    property string name
    property int count: 0
    signal clicked

    implicitHeight: 60

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 2
        anchors.bottomMargin: 2
        radius: Theme.radiusM
        color: area.containsMouse ? Theme.card : "transparent"
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 12
        anchors.rightMargin: 16
        spacing: 14

        Rectangle {
            Layout.preferredWidth: 44
            Layout.preferredHeight: 44
            radius: 14
            color: Theme.alpha(Theme.primary, 0.14)
            Icon {
                anchors.centerIn: parent
                name: "folder"
                size: 24
                color: Theme.primary
            }
        }
        Label {
            Layout.fillWidth: true
            text: root.name
            color: Theme.text
            font.pixelSize: 15
            font.weight: Font.Medium
            elide: Text.ElideMiddle
        }
        Label {
            text: Theme.songs(root.count)
            color: Theme.textMuted
            font.pixelSize: 13
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}

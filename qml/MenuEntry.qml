import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// One line of a popup menu.
Rectangle {
    id: root

    property string text
    property string icon
    property string detail
    property bool danger: false
    property bool checked: false     // a tick at the right: the current choice
    signal triggered

    // roomier on a phone, where it is a finger that has to hit it
    readonly property bool touch: Platform.isMobile
    implicitHeight: touch ? 54 : 44
    implicitWidth: 240
    radius: 14
    color: (touch ? area.pressed : area.containsMouse) ? Theme.cardHigh : "transparent"

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: root.touch ? 8 : 12
        anchors.rightMargin: 14
        spacing: root.touch ? 16 : 12

        Icon {
            visible: root.icon.length > 0
            name: root.icon
            size: root.touch ? 24 : 20
            color: root.danger ? Theme.error : Theme.textDim
        }
        Label {
            Layout.fillWidth: true
            text: root.text
            color: root.danger ? Theme.error : Theme.text
            font.pixelSize: root.touch ? 16 : 14
            elide: Text.ElideRight
        }
        Icon {
            visible: root.checked
            name: "check"
            size: 20
            color: Theme.primary
        }
        Label {
            visible: root.detail.length > 0
            text: root.detail
            color: Theme.textMuted
            font.pixelSize: 12
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.triggered()
    }
}

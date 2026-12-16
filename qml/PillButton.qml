import QtQuick
import QtQuick.Controls.Basic

// Text button with an optional icon: filled (primary) or tonal.
Rectangle {
    id: root

    property string text
    property string icon
    property bool filled: true
    property bool danger: false
    readonly property color foreground: filled ? Theme.textOnPrimary : Theme.text
    signal clicked

    implicitHeight: 44
    implicitWidth: row.implicitWidth + (text.length > 0 ? 40 : 24)
    radius: height / 2
    color: filled ? (danger ? Theme.error : Theme.primary) : Theme.cardHigh
    opacity: enabled ? 1 : 0.38
    scale: area.pressed ? 0.97 : 1

    Behavior on scale {
        NumberAnimation { duration: 90 }
    }

    Rectangle {
        anchors.fill: parent
        radius: parent.radius
        color: root.foreground
        opacity: area.pressed ? 0.14 : (area.containsMouse ? 0.08 : 0)
    }

    Row {
        id: row
        anchors.centerIn: parent
        spacing: root.text.length > 0 ? 8 : 0

        Icon {
            visible: root.icon.length > 0
            anchors.verticalCenter: parent.verticalCenter
            name: root.icon
            size: 20
            color: root.foreground
        }
        Label {
            anchors.verticalCenter: parent.verticalCenter
            text: root.text
            color: root.foreground
            font.pixelSize: 15
            font.weight: Font.Medium
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        enabled: root.enabled
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}

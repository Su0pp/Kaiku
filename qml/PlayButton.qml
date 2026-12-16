import QtQuick

// The big play/pause button. It is a circle while paused and morphs into a
// rounded square while playing (Material 3 Expressive shape morph).
Rectangle {
    id: root

    property bool playing: false
    signal clicked

    implicitWidth: 64
    implicitHeight: 64
    radius: playing ? 22 : width / 2
    color: Theme.primary
    opacity: enabled ? 1 : 0.38
    scale: area.pressed ? 0.94 : 1

    Behavior on radius {
        NumberAnimation { duration: 260; easing.type: Easing.OutCubic }
    }
    Behavior on scale {
        NumberAnimation { duration: 100 }
    }

    Rectangle {
        anchors.fill: parent
        radius: parent.radius
        color: Theme.textOnPrimary
        opacity: area.pressed ? 0.14 : (area.containsMouse ? 0.08 : 0)
        Behavior on opacity {
            NumberAnimation { duration: 120 }
        }
    }

    Icon {
        anchors.centerIn: parent
        name: root.playing ? "pause" : "play"
        color: Theme.textOnPrimary
        size: 32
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

import QtQuick

// Round icon button with a hover/press state layer.
Rectangle {
    id: root

    property string icon
    property bool active: false
    property real iconSize: 22
    property color iconColor: active ? Theme.primary : Theme.textDim
    property bool secondary: false // it does something on a right click too
    signal clicked
    signal rightClicked

    implicitWidth: 44
    implicitHeight: 44
    radius: height / 2
    color: active ? Theme.alpha(Theme.primary, 0.16) : "transparent"
    opacity: enabled ? 1 : 0.38

    Rectangle {
        anchors.fill: parent
        radius: parent.radius
        color: Theme.text
        opacity: area.pressed ? 0.14 : (area.containsMouse ? 0.08 : 0)
        Behavior on opacity {
            NumberAnimation { duration: 120 }
        }
    }

    Icon {
        anchors.centerIn: parent
        name: root.icon
        color: root.iconColor
        size: root.iconSize
    }

    // A MouseArea rather than a TapHandler: it accepts the press, so the press
    // stops here instead of also reaching whatever sits behind the button
    // (see the catch-all MouseArea in PlayerBar).
    MouseArea {
        id: area
        anchors.fill: parent
        enabled: root.enabled
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        acceptedButtons: root.secondary ? Qt.LeftButton | Qt.RightButton : Qt.LeftButton
        onClicked: (mouse) => mouse.button === Qt.RightButton ? root.rightClicked() : root.clicked()
    }
}

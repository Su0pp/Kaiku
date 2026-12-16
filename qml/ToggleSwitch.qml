import QtQuick
import QtQuick.Controls.Basic

// An on / off switch in the app's colours.
Switch {
    id: root

    implicitWidth: 52
    implicitHeight: 32
    indicator: Rectangle {
        x: root.leftPadding
        y: (parent.height - height) / 2
        width: 52
        height: 32
        radius: 16
        color: root.checked ? Theme.primary : Theme.cardHigh
        border.color: root.checked ? Theme.primary : Theme.outline
        border.width: 2
        Rectangle {
            width: root.checked ? 24 : 16
            height: width
            radius: width / 2
            anchors.verticalCenter: parent.verticalCenter
            x: root.checked ? parent.width - width - 4 : 8
            color: root.checked ? Theme.textOnPrimary : Theme.textMuted
            Behavior on x { NumberAnimation { duration: 120 } }
            Behavior on width { NumberAnimation { duration: 120 } }
        }
    }
    contentItem: Item {}
}

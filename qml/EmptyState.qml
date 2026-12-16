import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

ColumnLayout {
    id: root

    property string icon: "note"
    property string title
    property string subtitle
    property string actionText
    signal actionClicked

    spacing: 12

    Rectangle {
        Layout.alignment: Qt.AlignHCenter
        implicitWidth: 96
        implicitHeight: 96
        radius: 32
        color: Theme.alpha(Theme.primary, 0.14)

        Icon {
            anchors.centerIn: parent
            name: root.icon
            color: Theme.primary
            size: 44
        }
    }

    Label {
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: 8
        text: root.title
        color: Theme.text
        font.pixelSize: 22
        font.weight: Font.Medium
    }

    Label {
        Layout.alignment: Qt.AlignHCenter
        Layout.maximumWidth: 360
        visible: text.length > 0
        text: root.subtitle
        color: Theme.textMuted
        font.pixelSize: 14
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
    }

    Rectangle {
        Layout.alignment: Qt.AlignHCenter
        Layout.topMargin: 12
        visible: root.actionText.length > 0
        implicitWidth: actionLabel.implicitWidth + 48
        implicitHeight: 48
        radius: 24
        color: Theme.primary

        Rectangle {
            anchors.fill: parent
            radius: parent.radius
            color: Theme.textOnPrimary
            opacity: actionTap.pressed ? 0.14 : (actionHover.hovered ? 0.08 : 0)
        }
        Label {
            id: actionLabel
            anchors.centerIn: parent
            text: root.actionText
            color: Theme.textOnPrimary
            font.pixelSize: 15
            font.weight: Font.Medium
        }
        HoverHandler {
            id: actionHover
            cursorShape: Qt.PointingHandCursor
        }
        TapHandler {
            id: actionTap
            onTapped: root.actionClicked()
        }
    }
}

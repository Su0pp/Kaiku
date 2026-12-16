import QtQuick
import QtQuick.Controls.Basic

// "Queue | Recently played": the selected tab is bright with an underline.
Row {
    id: root

    property int current: 0
    property color ink: Theme.text
    property color dim: Theme.textMuted
    signal picked(int index)

    spacing: 22

    Repeater {
        model: [qsTr("Queue"), qsTr("Recently played")]

        delegate: Item {
            id: tab
            required property int index
            required property string modelData
            readonly property bool selected: root.current === index
            objectName: index === 0 ? "tab_queue" : "tab_recent"
            width: label.implicitWidth
            height: 40

            Label {
                id: label
                anchors.verticalCenter: parent.verticalCenter
                anchors.verticalCenterOffset: -2
                text: tab.modelData
                color: tab.selected ? root.ink : (area.containsMouse ? Theme.alpha(root.ink, 0.8) : root.dim)
                font.pixelSize: 16
                font.weight: tab.selected ? Font.Bold : Font.Medium
            }
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 3
                radius: 1.5
                color: Theme.primary
                opacity: tab.selected ? 1 : 0
                Behavior on opacity {
                    NumberAnimation { duration: 120 }
                }
            }
            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.picked(tab.index)
            }
        }
    }
}

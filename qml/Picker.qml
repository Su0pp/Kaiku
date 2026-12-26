import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A button that shows the current choice and opens a short list of the others.
Rectangle {
    id: root

    property var options: []      // [{key, label}]
    property string current
    readonly property string currentLabel: {
        for (const o of options)
            if (o.key === current)
                return o.label
        return ""
    }
    signal picked(string key)

    implicitHeight: 40
    implicitWidth: row.implicitWidth + 28
    radius: 20
    color: area.containsMouse || popup.opened ? Theme.outline : Theme.cardHigh

    Row {
        id: row
        anchors.centerIn: parent
        spacing: 6
        Label {
            anchors.verticalCenter: parent.verticalCenter
            text: root.currentLabel
            color: Theme.text
            font.pixelSize: 14
        }
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: "arrowDown"
            size: 16
            color: Theme.textDim
        }
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: {
            const p = root.mapToItem(Overlay.overlay, 0, root.height + 4)
            popup.x = Math.max(8, Math.min(p.x, Overlay.overlay.width - popup.width - 8))
            popup.y = Math.min(p.y, Overlay.overlay.height - popup.implicitHeight - 8)
            popup.open()
        }
    }

    Popup {
        id: popup
        parent: Overlay.overlay
        padding: 8
        width: Math.max(root.width, 200)
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            radius: 18
            color: Theme.card
            border.color: Theme.outline
        }
        contentItem: ColumnLayout {
            spacing: 0
            Column { // (not straight in the layout: rows that change while hidden can crash it, Qt 6.4)
                Layout.fillWidth: true
                visible: optionRows.count > 0
                spacing: 0
                Repeater {
                    id: optionRows
                    model: root.options
                    delegate: MenuEntry {
                        required property var modelData
                        objectName: "pick_" + modelData.key
                        width: parent ? parent.width : 0
                        text: modelData.label
                        checked: modelData.key === root.current
                        onTriggered: {
                            popup.close()
                            root.picked(modelData.key)
                        }
                    }
                }
            }
        }
    }
}

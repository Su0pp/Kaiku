import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Where the sound goes: the system's default, or one of the connected outputs. Opens above a button.
//
//   outputPopup.openAt(button)
Popup {
    id: root

    parent: Overlay.overlay
    width: Math.min(360, parent.width - 32)
    padding: 12
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    function openAt(item) {
        Player.refreshAudioDevices()
        const p = item.mapToItem(Overlay.overlay, item.width / 2, 0)
        x = Math.max(16, Math.min(p.x - width / 2, parent.width - width - 16))
        y = Qt.binding(() => Math.max(16, p.y - height - 12))
        open()
    }
    // something may be plugged in while the list is open
    Timer {
        interval: 1500
        repeat: true
        running: root.opened
        onTriggered: Player.refreshAudioDevices()
    }

    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }
    contentItem: ColumnLayout {
        spacing: 2
        Label {
            Layout.leftMargin: 10
            Layout.topMargin: 4
            Layout.bottomMargin: 6
            text: qsTr("Audio output")
            color: Theme.text
            font.pixelSize: 16
            font.weight: Font.Medium
        }
        Column { // (not straight in the layout: rows that change while hidden can crash it, Qt 6.4)
            Layout.fillWidth: true
            visible: deviceRows.count > 0
            spacing: 2
            Repeater {
                id: deviceRows
                model: Player.audioDevices
                delegate: MenuEntry {
                    required property int index
                    required property var modelData
                    objectName: "output_" + index
                    width: parent ? parent.width : 0
                    text: modelData.missing ? qsTr("%1 (not connected)").arg(modelData.label) : modelData.label
                    checked: modelData.name === Player.audioDevice
                    onTriggered: {
                        root.close()
                        Player.audioDevice = modelData.name
                    }
                }
            }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

// What to convert to: format, quality, and whether compressed songs count (converter = Converter). Used in the window
// "Convert" and in Settings, for music on its way to another device.
Column {
    id: root

    property string namePrefix: ""
    spacing: 12

    component Choice: Rectangle {
        id: chip
        property alias text: label.text
        property bool selected: false
        signal picked()
        width: label.implicitWidth + 26
        height: 34
        radius: 17
        color: selected ? Theme.primaryContainer : area.containsMouse ? Theme.outline : Theme.cardHigh
        Label {
            id: label
            anchors.centerIn: parent
            color: chip.selected ? Theme.text : Theme.textDim
            font.pixelSize: 13
            font.weight: chip.selected ? Font.Medium : Font.Normal
        }
        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: chip.picked()
        }
    }

    Flow {
        width: parent.width
        spacing: 6
        Repeater {
            model: ["opus", "mp3"]
            delegate: Choice {
                required property string modelData
                objectName: root.namePrefix + "convertFormat_" + modelData
                text: modelData === "opus" ? "Opus" : "MP3"
                selected: Converter.format === modelData
                onPicked: Converter.format = modelData
            }
        }
        Item { width: 10; height: 34 }
        Repeater {
            model: Converter.format === "mp3" ? [192, 256, 320] : [96, 128, 160, 192]
            delegate: Choice {
                required property int modelData
                objectName: root.namePrefix + "convertKbps_" + modelData
                text: qsTr("%1 kbps").arg(modelData)
                selected: Converter.kbps === modelData
                onPicked: Converter.kbps = modelData
            }
        }
    }
    Label {
        width: parent.width
        text: Converter.format === "mp3" ? qsTr("MP3 plays on everything, but needs more space than Opus to sound the same")
                                         : qsTr("For most ears Opus sounds like the original from 128 kbps on")
        color: Theme.textMuted
        font.pixelSize: 13
        wrapMode: Text.WordWrap
    }
    Item {
        width: parent.width
        height: Math.max(lossySwitch.height, lossyText.height)
        Column {
            id: lossyText
            anchors.verticalCenter: parent.verticalCenter
            anchors.left: parent.left
            anchors.right: lossySwitch.left
            anchors.rightMargin: 16
            Label {
                width: parent.width
                text: qsTr("Also songs that are compressed already")
                color: Theme.text
                font.pixelSize: 15
                wrapMode: Text.WordWrap
            }
            Label {
                width: parent.width
                text: qsTr("MP3, AAC and Ogg, if they get clearly smaller. They lose a little quality a second time. Off: only FLAC and other lossless files")
                color: Theme.textMuted
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
        }
        ToggleSwitch {
            id: lossySwitch
            objectName: root.namePrefix + "convertLossy"
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            checked: Converter.lossy
            onToggled: Converter.lossy = checked
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// What the other device plays, with buttons for it, and the two ways to take the music along (see DevicePage).
ColumnLayout {
    id: root

    property var app
    property int coverSide: 280
    readonly property var there: DeviceRemote.there
    readonly property bool song: there.song === true
    spacing: 12

    Rectangle {
        Layout.alignment: Qt.AlignHCenter
        Layout.preferredWidth: root.coverSide
        Layout.preferredHeight: root.coverSide
        radius: root.coverSide * 0.1
        color: Theme.cardHigh
        Icon {
            anchors.centerIn: parent
            visible: art.status !== Image.Ready
            name: "note"
            color: Theme.textMuted
            size: 64
        }
        Image {
            id: art
            objectName: "deviceCover"
            anchors.fill: parent
            source: DeviceRemote.cover.length > 0 ? "image://cover/" + DeviceRemote.cover + "?r=0.1" : ""
            sourceSize: Qt.size(640, 640)
            fillMode: Image.PreserveAspectFit
            asynchronous: true
        }
    }
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 2
        Label {
            objectName: "deviceTitle"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: root.song ? root.there.title : root.there.song === false ? qsTr("Nothing is playing there") : ""
            color: Theme.text
            font.pixelSize: 20
            font.weight: Font.Medium
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: root.song ? root.there.artist : ""
            color: Theme.textDim
            font.pixelSize: 14
            elide: Text.ElideRight
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        Label {
            Layout.preferredWidth: 44
            horizontalAlignment: Text.AlignRight
            text: Theme.fmt(seek.pressed ? seek.value : DeviceRemote.position)
            color: Theme.textDim
            font.pixelSize: 12
        }
        PillSlider {
            id: seek
            objectName: "deviceSeek"
            Layout.fillWidth: true
            from: 0
            to: Math.max(1, root.there.duration ?? 1)
            enabled: root.song
            Binding on value {
                when: !seek.pressed
                value: DeviceRemote.position
                restoreMode: Binding.RestoreNone
            }
            onPressedChanged: if (!pressed) DeviceRemote.press("seek", value)
        }
        Label {
            Layout.preferredWidth: 44
            text: Theme.fmt(root.there.duration ?? 0)
            color: Theme.textDim
            font.pixelSize: 12
        }
    }

    RowLayout {
        Layout.alignment: Qt.AlignHCenter
        spacing: 8
        enabled: root.song
        IconButton {
            objectName: "deviceShuffle"
            icon: "shuffle"
            active: root.there.shuffle === true
            onClicked: DeviceRemote.press("shuffle")
        }
        IconButton {
            objectName: "devicePrevious"
            icon: "previous"
            iconSize: 26
            iconColor: Theme.text
            onClicked: DeviceRemote.press("previous")
        }
        PlayButton {
            objectName: "devicePlay"
            playing: root.there.playing === true
            onClicked: DeviceRemote.press("toggle")
        }
        IconButton {
            objectName: "deviceNext"
            icon: "next"
            iconSize: 26
            iconColor: Theme.text
            onClicked: DeviceRemote.press("next")
        }
        IconButton {
            objectName: "deviceRepeat"
            icon: root.there.repeat === 2 ? "repeatOne" : "repeat"
            active: (root.there.repeat ?? 0) !== 0
            onClicked: DeviceRemote.press("repeat")
        }
    }

    RowLayout { // (a phone has its volume keys)
        Layout.alignment: Qt.AlignHCenter
        visible: (root.there.volume ?? -1) >= 0
        spacing: 4
        IconButton {
            objectName: "deviceMute"
            icon: root.there.muted || root.there.volume === 0 ? "mute" : root.there.volume < 0.4 ? "volumeLow" : "volume"
            onClicked: DeviceRemote.press("mute")
        }
        PillSlider {
            id: volume
            objectName: "deviceVolume"
            Layout.preferredWidth: 220
            from: 0
            to: 1
            Binding on value {
                when: !volume.pressed
                value: root.there.muted ? 0 : root.there.volume ?? 0
                restoreMode: Binding.RestoreNone
            }
            onMoved: DeviceRemote.press("volume", value)
        }
    }

    PillButton {
        objectName: "continueHere"
        Layout.topMargin: 4
        Layout.alignment: Qt.AlignHCenter
        enabled: root.song && !DeviceRemote.moving
        text: qsTr("Continue on this device")
        onClicked: DeviceRemote.continueHere()
    }
    ColumnLayout {
        Layout.fillWidth: true
        visible: Player.hasCurrent
        spacing: 6
        PillButton {
            objectName: "continueThere"
            Layout.alignment: Qt.AlignHCenter
            Layout.maximumWidth: root.width
            enabled: !DeviceRemote.moving
            filled: false
            text: qsTr("Move this device's music there")
            onClicked: DeviceRemote.continueThere()
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Here: %1, at %2").arg(Player.title).arg(Theme.fmt(Player.position))
            color: Theme.textDim
            font.pixelSize: 13
            elide: Text.ElideMiddle
        }
    }
}

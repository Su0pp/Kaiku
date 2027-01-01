import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The player of a paired device (deviceRemote = DeviceRemote): its song, its controls, its queue. Opened with
// app.openDevice(id). It is connected for as long as this page is the one shown.
Item {
    id: root

    property var app
    readonly property bool wide: width > 720
    readonly property var paired: DeviceSync.devices.filter(d => d.paired)
    readonly property int current: DeviceRemote.there.index ?? -1

    Connections {
        target: root.app
        function onSectionChanged() { if (root.app.section !== "device") DeviceRemote.close() }
    }

    Column {
        id: head
        width: parent.width
        spacing: 10
        Flow { // which one
            x: 4
            width: parent.width - 8
            spacing: 8
            Repeater {
                model: root.paired
                delegate: PillButton {
                    required property var modelData
                    required property int index
                    objectName: "device_" + index
                    implicitHeight: 38
                    filled: modelData.id === DeviceRemote.deviceId
                    text: modelData.name
                    onClicked: DeviceRemote.open(modelData.id)
                }
            }
        }
        Label {
            objectName: "deviceProblem"
            x: 4
            width: parent.width - 8
            visible: !DeviceRemote.connected
            text: DeviceRemote.deviceId.length === 0 ? qsTr("Pair a device in Settings, Sync")
                  : DeviceRemote.problem.length > 0 ? DeviceRemote.problem + ". " + qsTr("Trying again…") : qsTr("Connecting…")
            color: Theme.textDim
            font.pixelSize: 14
            wrapMode: Text.Wrap
        }
    }

    Component {
        id: controls
        Item {
            // (as the head of the list it is as wide as that, and leaves some air below)
            implicitHeight: box.implicitHeight + 24
            DeviceControls {
                id: box
                objectName: "deviceControls"
                app: root.app
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.min(parent.width - 8, 440)
                coverSide: root.wide ? Math.max(120, Math.min(300, root.height - 430)) : Math.max(140, Math.min(260, root.height * 0.32))
            }
        }
    }

    Flickable { // beside the list
        id: side
        visible: root.wide && DeviceRemote.connected
        anchors { left: parent.left; top: head.bottom; topMargin: 12; bottom: parent.bottom }
        width: Math.min(460, parent.width * 0.48)
        contentWidth: width
        contentHeight: sideLoader.height
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        Loader {
            id: sideLoader
            width: side.width
            active: root.wide
            sourceComponent: controls
        }
    }

    ListView {
        id: list
        objectName: "deviceQueue"
        visible: DeviceRemote.connected
        anchors {
            left: root.wide ? side.right : parent.left
            leftMargin: root.wide ? 16 : 0
            right: parent.right
            top: head.bottom
            topMargin: 12
            bottom: parent.bottom
        }
        clip: true
        property bool fromTop: true // not scrolled down by a finger
        onMovementEnded: fromTop = atYBeginning
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        WheelScroll { view: list }
        footer: Item { width: 1; height: root.app ? root.app.barSpace : 12 }
        header: Loader {
            width: list.width
            active: !root.wide
            height: active ? implicitHeight : 0
            // (it grows by a button when a song starts here: the list would stay where it was and cut the cover off)
            onHeightChanged: if (list.fromTop) Qt.callLater(list.positionViewAtBeginning)
            sourceComponent: controls
        }
        model: DeviceRemote.queue
        // beside the controls the list starts at the song that plays; below them it starts with the controls
        onModelChanged: Qt.callLater(place)
        function place() {
            const first = count > 0 ? DeviceRemote.queue[0].index : 0
            if (root.wide && root.current > first) positionViewAtIndex(Math.min(count - 1, root.current - first), ListView.Center)
        }
        delegate: Rectangle {
            id: row
            required property var modelData
            required property int index
            readonly property bool playing: modelData.index === root.current
            objectName: "deviceQueue_" + index
            width: list.width - 12
            height: 56
            radius: Theme.radiusS
            color: playing ? Theme.alpha(Theme.primary, 0.14) : rowArea.containsMouse ? Theme.alpha(Theme.text, 0.06) : "transparent"
            RowLayout {
                anchors { fill: parent; leftMargin: 12; rightMargin: 12 }
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.title
                        color: row.playing ? Theme.primary : Theme.text
                        font.pixelSize: 15
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.modelData.artist
                        color: Theme.textDim
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                }
                Label {
                    text: Theme.fmt(row.modelData.duration)
                    color: Theme.textDim
                    font.pixelSize: 13
                }
            }
            MouseArea {
                id: rowArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: DeviceRemote.press("jump", row.modelData.index)
            }
        }
    }
}

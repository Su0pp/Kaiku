import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The play queue inside the full-screen player, where the lyrics normally are.
Item {
    id: root

    property var app
    signal closeRequested

    readonly property alias list: list
    readonly property alias recentList: recentList
    property int tab: 0               // 0 = the queue, 1 = recently played
    readonly property color ink: "#ffffff"

    // Bring the playing song to the top whenever it changes or the view opens.
    function showCurrent() {
        if (Player.queuePosition >= 0)
            list.positionViewAtIndex(Player.queuePosition, ListView.Beginning)
    }
    Timer {
        id: settle
        interval: 40
        onTriggered: root.showCurrent()
    }
    onVisibleChanged: if (visible) settle.restart()
    onTabChanged: if (tab === 0) settle.restart(); else recentList.positionViewAtBeginning()
    Connections {
        target: Player
        function onCurrentChanged() { if (root.visible) settle.restart() }
    }

    // a dark, see-through sheet so the rows read well on any cover
    Rectangle {
        anchors.fill: parent
        radius: Theme.radiusL
        color: Qt.rgba(0, 0, 0, 0.34)
        border.width: 1
        border.color: Qt.rgba(1, 1, 1, 0.08)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        anchors.topMargin: 16
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.maximumWidth: root.width - 24 // (a layout widens every child to the widest one: the rows went past the sheet)
            Layout.leftMargin: 8
            spacing: 8

            QueueTabs {
                objectName: "fullQueueTabs"
                current: root.tab
                ink: root.ink
                dim: Qt.rgba(1, 1, 1, 0.55)
                onPicked: (i) => root.tab = i
            }
            Item {
                Layout.fillWidth: true
            }
            PillButton {
                objectName: "fullClearQueue"
                implicitHeight: 38
                filled: false
                visible: root.tab === 0 && Player.queueLength > 0
                icon: "delete"
                text: root.width >= 400 ? qsTr("Clear") : "" // just the bin on a narrow phone, so the header fits
                onClicked: Player.clearQueue()
            }
            IconButton {
                objectName: "fullQueueClose"
                implicitWidth: 40
                implicitHeight: 40
                icon: "close"
                iconColor: root.ink
                onClicked: root.closeRequested()
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.maximumWidth: root.width - 24
            clip: true

            TrackList {
                id: list
                objectName: "fullQueueList"
                dndFull: true
                anchors.fill: parent
                app: root.app
                kind: "queue"
                queueHeadings: true
                model: Player.queue
                visible: root.tab === 0 && count > 0
                onRowActivated: (row) => Player.jumpTo(row)
            }
            TrackList {
                id: recentList
                objectName: "fullRecentList"
                anchors.fill: parent
                app: root.app
                kind: "songs"
                model: Library.recent
                visible: root.tab === 1 && count > 0
                onRowActivated: (row) => Player.playModel(Library.recent, row)
            }

            EmptyState {
                anchors.centerIn: parent
                visible: root.tab === 1 && Library.recent.count === 0
                icon: "clock"
                title: qsTr("Nothing played yet")
                subtitle: qsTr("Songs show up here once you have listened to them for a while.")
            }
            // an empty queue takes songs dropped on it
            Item {
                id: emptyDrop
                anchors.fill: parent
                property bool over: false
                property bool dndFull: true
                function dndAccepts(dnd) { return root.tab === 0 && Player.queueLength === 0 }
                function dndOver() { over = true }
                function dndLeave() { over = false }
                function dndDrop(dnd) { over = false; Player.enqueueIds(dnd.ids) }
                Component.onCompleted: if (root.app && root.app.dnd) root.app.dnd.register(emptyDrop)
                Component.onDestruction: if (root.app && root.app.dnd) root.app.dnd.unregister(emptyDrop)
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 4
                    visible: emptyDrop.over
                    radius: Theme.radiusM
                    color: Theme.alpha(Theme.primary, 0.12)
                    border.width: 2
                    border.color: Theme.primary
                }
            }
            EmptyState {
                anchors.centerIn: parent
                visible: root.tab === 0 && Player.queueLength === 0
                icon: "queue"
                title: qsTr("The queue is empty")
                subtitle: qsTr("Play something, or use “Add to queue” on any song.")
            }
        }
    }
}

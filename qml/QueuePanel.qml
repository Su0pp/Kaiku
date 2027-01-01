import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The play queue as a panel on the right of the window.
Rectangle {
    id: root

    property var app
    signal closeRequested

    readonly property alias list: list
    readonly property alias recentList: recentList
    property int tab: 0               // 0 = the queue, 1 = recently played

    color: Theme.surface
    radius: Theme.radiusL
    clip: true

    // Bring the playing song to the top whenever it changes or the panel opens.
    function showCurrent() {
        if (Player.queuePosition >= 0)
            list.positionViewAtIndex(Player.queuePosition, ListView.Beginning)
    }
    // (after a beat: row heights change when the headings move to a new row)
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

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        anchors.topMargin: 16
        spacing: 6

        RowLayout {
            id: header
            Layout.fillWidth: true
            Layout.maximumWidth: root.width - 24 // (a layout widens every child to the widest one: the header went past the panel)
            Layout.leftMargin: 8
            spacing: 8

            // "Clear" with its word only when everything fits (font sizes differ between systems): else just the bin
            readonly property bool roomForWord: tabs.implicitWidth + clearProbe.implicitWidth + 40 + 3 * spacing <= root.width - 24 - 8
            PillButton {
                id: clearProbe // measures the full button, never shown
                visible: false
                implicitHeight: 38
                filled: false
                icon: "delete"
                text: qsTr("Clear")
            }

            QueueTabs {
                id: tabs
                current: root.tab
                onPicked: (i) => root.tab = i
            }
            Item {
                Layout.fillWidth: true
            }
            PillButton {
                objectName: "clearQueue"
                implicitHeight: 38
                filled: false
                visible: root.tab === 0 && Player.queueLength > 0
                icon: "delete"
                text: header.roomForWord ? qsTr("Clear") : ""
                onClicked: Player.clearQueue()
            }
            IconButton {
                objectName: "queueClose"
                implicitWidth: 40
                implicitHeight: 40
                icon: "close"
                onClicked: root.closeRequested()
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.maximumWidth: root.width - 24

            TrackList {
                id: list
                objectName: "queueList"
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
                objectName: "recentList"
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
                property bool dndFull: false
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

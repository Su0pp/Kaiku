import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The Library page: every song as a list, or the folders on disk. Both can be
// sorted. A search always shows the flat list, whatever view is chosen.
Item {
    id: root

    property var app
    readonly property var tracks: Library.tracks
    readonly property alias list: list          // the flat list
    readonly property alias folderList: folderList
    readonly property bool hasMusic: root.tracks.totalCount > 0
    readonly property bool showFolders: Library.libraryView === "folders" && root.tracks.filter.length === 0
    // on the desktop the folders are a tree on the left with the songs of the chosen folder (and the folders
    // inside it) on the right; a phone drills down folder by folder
    readonly property bool treeMode: showFolders && !(app && app.compact)

    // --- folder view state ------------------------------------------------------
    // "" = the top: the library folders (or straight into it when there is only one)
    property string folderPath: ""
    readonly property string shownFolder: folderPath === "" && Library.folders.length === 1 ? Library.folders[0] : folderPath
    property var subfolders: []
    readonly property var crumbs: (Library.folders.length > 1 ? [{name: qsTr("Library"), path: ""}] : [])
                                  .concat(Library.folderCrumbs(shownFolder))
    function openFolder(path) { folderPath = path }
    function refreshFolders() {
        if (!showFolders) return // (it goes through the whole library: only for the view that needs it)
        if (treeMode && shownFolder === "" && Library.folders.length > 1) {
            openFolder(Library.folderEntries("")[0].path) // the tree always has a folder chosen
            return
        }
        Library.openFolder(shownFolder, treeMode)
        subfolders = Library.folderEntries(shownFolder)
    }
    onShownFolderChanged: refreshFolders()
    onShowFoldersChanged: refreshFolders()
    onTreeModeChanged: {
        refreshFolders()
        if (treeMode)
            tree.reveal(shownFolder)
    }
    Component.onCompleted: refreshFolders()
    Connections {
        target: Library
        function onScanFinished() { root.refreshFolders() }
        function onFoldersChanged() { root.refreshFolders() }
    }
    Connections {
        target: Library.tracks
        function onCountChanged() { root.refreshFolders() }
    }

    readonly property var sortNames: ({"default": qsTr("Default"), title: qsTr("Title"), artist: qsTr("Artist"),
                                       album: qsTr("Album"), duration: qsTr("Duration"), added: qsTr("Recently added")})

    SortMenu {
        id: sortMenu
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 4

        // --- view switch + sort ------------------------------------------------------
        RowLayout {
            id: toolbar
            Layout.fillWidth: true
            Layout.leftMargin: 4
            Layout.rightMargin: 12
            Layout.preferredHeight: 44
            visible: root.hasMusic
            spacing: 12

            Rectangle {
                id: viewSwitch
                implicitWidth: switchRow.implicitWidth + 8
                implicitHeight: 40
                radius: 20
                color: Theme.card

                Row {
                    id: switchRow
                    anchors.centerIn: parent
                    spacing: 2

                    Repeater {
                        model: [
                            {id: "list", icon: "playlist", label: qsTr("List")},
                            {id: "folders", icon: "folder", label: qsTr("Folders")}
                        ]
                        delegate: Rectangle {
                            id: seg
                            required property var modelData
                            readonly property bool selected: Library.libraryView === modelData.id
                            objectName: "view_" + modelData.id
                            width: segRow.implicitWidth + 28
                            height: 32
                            radius: 16
                            color: selected ? Theme.primaryContainer : segArea.containsMouse ? Theme.cardHigh : "transparent"
                            Row {
                                id: segRow
                                anchors.centerIn: parent
                                spacing: 6
                                Icon {
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: seg.modelData.icon
                                    size: 18
                                    color: seg.selected ? Theme.text : Theme.textDim
                                }
                                Label {
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: seg.modelData.label
                                    color: seg.selected ? Theme.text : Theme.textDim
                                    font.pixelSize: 13
                                    font.weight: seg.selected ? Font.Medium : Font.Normal
                                }
                            }
                            MouseArea {
                                id: segArea
                                anchors.fill: parent
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: Library.libraryView = seg.modelData.id
                            }
                        }
                    }
                }
            }

            Item {
                Layout.fillWidth: true
            }

            PillButton {
                id: healthButton
                objectName: "healthButton"
                implicitHeight: 40
                filled: false
                icon: "check"
                text: root.app.compact ? "" : qsTr("Health")
                onClicked: root.app.goTo("health")
            }

            Rectangle {
                id: sortButton
                objectName: "sortButton"
                implicitWidth: sortRow.implicitWidth + 28
                implicitHeight: 40
                radius: 20
                color: sortArea.containsMouse || sortMenu.opened ? Theme.cardHigh : Theme.card

                Row {
                    id: sortRow
                    anchors.centerIn: parent
                    spacing: 8
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: "sort"
                        size: 18
                        color: Theme.textDim
                    }
                    Label {
                        anchors.verticalCenter: parent.verticalCenter
                        objectName: "sortLabel"
                        text: qsTr("Sort: %1").arg(root.sortNames[Library.sortKey])
                        color: Theme.text
                        font.pixelSize: 13
                        font.weight: Font.Medium
                    }
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: Library.sortKey !== "default"
                        name: Library.sortDescending ? "arrowDown" : "arrowUp"
                        size: 16
                        color: Theme.primary
                    }
                }
                MouseArea {
                    id: sortArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: sortMenu.openAt(sortButton)
                }
            }
        }

        // --- where you are in the folder view -------------------------------------------------
        Row {
            id: crumbRow
            objectName: "crumbs"
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.preferredHeight: visible ? 34 : 0
            visible: root.hasMusic && root.showFolders && !root.treeMode
            spacing: 2
            clip: true

            Repeater {
                model: root.crumbs
                delegate: Row {
                    id: crumb
                    required property int index
                    required property var modelData
                    readonly property bool last: index === root.crumbs.length - 1
                    spacing: 2
                    height: 34

                    Rectangle {
                        objectName: "crumb"
                        width: crumbLabel.implicitWidth + 20
                        height: 30
                        anchors.verticalCenter: parent.verticalCenter
                        radius: 15
                        color: !crumb.last && crumbArea.containsMouse ? Theme.card : "transparent"
                        Label {
                            id: crumbLabel
                            anchors.centerIn: parent
                            text: crumb.modelData.name
                            color: crumb.last ? Theme.text : Theme.textDim
                            font.pixelSize: 14
                            font.weight: crumb.last ? Font.Medium : Font.Normal
                        }
                        MouseArea {
                            id: crumbArea
                            anchors.fill: parent
                            enabled: !crumb.last
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.openFolder(crumb.modelData.path)
                        }
                    }
                    Icon {
                        visible: !crumb.last
                        anchors.verticalCenter: parent.verticalCenter
                        name: "chevronRight"
                        size: 18
                        color: Theme.textMuted
                    }
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            // never wider than the page: the toolbar above can be wider than a phone's page, and a layout then
            // widens every row of the column to match, pushing the end of the list out of the window
            Layout.preferredWidth: root.width
            Layout.maximumWidth: root.width

            TrackList {
                id: list
                objectName: "trackList"
                anchors.fill: parent
                app: root.app
                kind: "songs"
                model: root.tracks
                visible: count > 0 && !root.showFolders
                focus: true
                onRowActivated: (row) => Player.playModel(root.tracks, row)
            }
            // the phone's A-Z strip (the letters follow the sort: title, artist or album)
            AlphaScroller {
                id: alpha
                objectName: "songsAlpha"
                view: list
                bottomSpace: root.app ? root.app.barSpace : 0
                function refresh() { runs = root.hasMusic && !root.showFolders ? Library.tracks.letterIndex() : [] }
                Component.onCompleted: refresh()
                Connections {
                    target: Library.tracks
                    function onModelReset() { alpha.refresh() }
                }
                Connections {
                    target: root
                    function onShowFoldersChanged() { alpha.refresh() }
                }
            }

            // the desktop's folder tree
            FolderTree {
                id: tree
                objectName: "folderTree"
                visible: root.treeMode && root.hasMusic
                anchors.left: parent.left
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.leftMargin: 8
                anchors.bottomMargin: 8
                width: 300
                selected: root.shownFolder
                onChosen: (path) => root.openFolder(path)
            }
            // what the chosen folder is, and what can be done with all its songs
            Rectangle {
                id: treeHead
                objectName: "treeHead"
                visible: root.treeMode && root.hasMusic
                anchors.left: tree.right
                anchors.leftMargin: 12
                anchors.right: parent.right
                anchors.top: parent.top
                height: 64
                radius: Theme.radiusL
                color: Theme.surface
                border.color: Theme.outline
                border.width: 1
                readonly property var here: root.crumbs.length > 0 ? root.crumbs[root.crumbs.length - 1] : ({name: "", path: ""})

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 12
                    anchors.rightMargin: 20
                    spacing: 10
                    PillButton {
                        objectName: "treePlay"
                        icon: "play"
                        text: qsTr("Play all")
                        enabled: Library.folderTracks.count > 0
                        onClicked: Player.playModel(Library.folderTracks, 0)
                    }
                    PillButton {
                        objectName: "treeShuffle"
                        icon: "shuffle"
                        text: qsTr("Shuffle")
                        filled: false
                        enabled: Library.folderTracks.count > 0
                        onClicked: Player.shuffleModel(Library.folderTracks)
                    }
                    IconButton {
                        id: treeMore
                        objectName: "treeMore"
                        implicitWidth: 44
                        implicitHeight: 44
                        icon: "more"
                        enabled: Library.folderTracks.count > 0
                        onClicked: root.app.trackMenu.openFor({kind: "collection", model: Library.folderTracks, title: treeHead.here.name},
                                                              treeMore, width / 2, height)
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: 6
                        spacing: 0
                        Label {
                            objectName: "treeName"
                            Layout.fillWidth: true
                            text: treeHead.here.name
                            color: Theme.text
                            font.pixelSize: 15
                            font.weight: Font.Medium
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: treeHead.here.path
                            color: Theme.textMuted
                            font.pixelSize: 12
                            elide: Text.ElideMiddle
                        }
                    }
                    Label {
                        objectName: "treeCount"
                        text: Theme.songs(Library.folderTracks.count)
                        color: Theme.textMuted
                        font.pixelSize: 13
                    }
                }
            }

            // the folders on disk: the folders inside this one, then its songs
            TrackList {
                id: folderList
                objectName: "folderList"
                anchors.fill: parent
                anchors.leftMargin: root.treeMode ? tree.width + 20 : 0
                anchors.topMargin: root.treeMode ? treeHead.height + 8 : 0
                app: root.app
                kind: "songs"
                model: Library.folderTracks
                visible: root.showFolders && root.hasMusic
                onRowActivated: (row) => Player.playModel(Library.folderTracks, row)

                header: Column {
                    width: folderList.width
                    Repeater {
                        model: root.treeMode ? [] : root.subfolders
                        delegate: FolderRow {
                            required property var modelData
                            objectName: "folderRow"
                            width: folderList.width
                            name: modelData.name
                            count: modelData.count
                            onClicked: root.openFolder(modelData.path)
                        }
                    }
                }
            }
            EmptyState {
                anchors.centerIn: parent
                visible: root.showFolders && root.hasMusic && (root.treeMode || root.subfolders.length === 0) && Library.folderTracks.count === 0
                icon: "folder"
                title: qsTr("This folder is empty")
                subtitle: qsTr("There are no songs in it.")
            }

            EmptyState {
                anchors.centerIn: parent
                visible: Library.folders.length === 0 && !Library.scanning
                icon: "folder"
                title: qsTr("Add your music folder")
                subtitle: qsTr("Kaiku indexes the folder and keeps the library in sync with what is on disk.")
                actionText: qsTr("Choose folder")
                onActionClicked: root.app.chooseFolder()
            }
            EmptyState {
                anchors.centerIn: parent
                visible: Library.folders.length > 0 && root.tracks.totalCount === 0
                icon: "note"
                title: Library.scanning ? qsTr("Scanning your library…") : qsTr("No music found")
                subtitle: Library.scanning ? "" : qsTr("There are no supported audio files in your folders yet.")
            }
            EmptyState {
                anchors.centerIn: parent
                visible: root.tracks.totalCount > 0 && root.tracks.count === 0
                icon: "search"
                title: qsTr("No matches")
                subtitle: qsTr("Nothing in your library matches “%1”.").arg(root.tracks.filter)
            }
        }
    }
}

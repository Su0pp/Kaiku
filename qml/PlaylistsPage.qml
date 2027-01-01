import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

Item {
    id: root
    property var app

    CardGrid {
        id: grid
        objectName: "playlistGrid"
        anchors.fill: parent
        app: root.app
        model: Library.playlists
        // the smart playlists, and then the ones you made (or a hint that there are none)
        header: Item {
            width: grid.width
            height: smartRow.implicitHeight + (Library.playlists.count > 0 ? 56 : 300) + (Platform.isMobile ? 40 : 0)

            HomeRow {
                id: smartRow
                objectName: "smartRow"
                width: parent.width
                title: qsTr("Smart playlists")
                // the numbers depend on plays, hearts and the library
                items: { Library.statsRevision; Library.favoritesRevision; Library.smartRevision; return Library.smartPlaylistCards() }
                fallbackIcon: "playlist"
                onItemClicked: (item) => root.app.showSmart(item.key)
                onItemPlayClicked: (item) => root.app.playSmart(item.key)
            }
            PillButton {
                objectName: "playlistsImport"
                anchors {
                    right: parent.right
                    rightMargin: 4
                    top: smartRow.bottom
                    topMargin: 2
                }
                icon: "folder"
                text: qsTr("Import playlist")
                filled: false
                onClicked: root.app.importPlaylist()
            }
            Label {
                visible: Library.playlists.count > 0
                anchors {
                    left: parent.left
                    leftMargin: 2
                    top: smartRow.bottom
                    topMargin: 6
                }
                text: qsTr("Your playlists")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
            }
            EmptyState {
                objectName: "playlistsEmpty"
                visible: Library.playlists.count === 0
                anchors {
                    horizontalCenter: parent.horizontalCenter
                    top: smartRow.bottom
                    topMargin: Platform.isMobile ? 70 : 30
                }
                icon: "playlist"
                title: qsTr("No playlists yet")
                subtitle: qsTr("Make one here, or choose “Add to playlist” on any song.")
                actionText: qsTr("New playlist")
                onActionClicked: root.app.newPlaylist()
            }
        }
        delegate: AlbumCard {
            id: card
            side: GridView.view.cellWidth
            // songs dragged onto the card go into the playlist
            function dndAccepts(dnd) { return true }
            function dndOver() { dropActive = true }
            function dndLeave() { dropActive = false }
            function dndDrop(dnd) { dropActive = false; Library.addToPlaylist(model.playlistId, dnd.ids) }
            Component.onCompleted: if (root.app && root.app.dnd) root.app.dnd.register(card)
            Component.onDestruction: if (root.app && root.app.dnd) root.app.dnd.unregister(card)
            GridView.onPooled: dropActive = false
            coverTrackId: model.coverTrackId
            title: model.name
            subtitle: Theme.songs(model.trackCount) + (model.duration > 0 ? " · " + Theme.fmtLong(model.duration) : "")
            fallbackIcon: "playlist"
            showPlay: model.trackCount > 0
            onClicked: root.app.showPlaylist(model.playlistId)
            onPlayClicked: root.app.playPlaylist(model.playlistId)
        }
    }
}

import QtQuick

Item {
    id: root
    property var app

    CardGrid {
        id: albumGrid
        objectName: "albumGrid"
        anchors.fill: parent
        anchors.rightMargin: alpha.active ? alpha.width - 4 : 0 // room for the A-Z strip
        app: root.app
        model: library.albums
        visible: count > 0
        delegate: AlbumCard {
            side: GridView.view.cellWidth
            coverTrackId: model.coverTrackId
            title: model.title
            subtitle: (model.year > 0 ? model.year + " · " : "") + model.artist
            showPlay: true
            onClicked: root.app.showAlbum(model.albumKey)
            onPlayClicked: root.app.playAlbum(model.albumKey)
        }
    }
    AlphaScroller {
        id: alpha
        objectName: "albumsAlpha"
        view: albumGrid
        bottomSpace: root.app ? root.app.barSpace : 0
        function refresh() { runs = library.albums.letterIndex() }
        Component.onCompleted: refresh()
        Connections {
            target: library.albums
            function onModelReset() { alpha.refresh() }
        }
    }
    EmptyState {
        anchors.centerIn: parent
        visible: library.albums.count === 0
        icon: library.albums.totalCount === 0 ? "album" : "search"
        title: library.albums.totalCount === 0 ? qsTr("No albums yet") : qsTr("No matches")
        subtitle: library.albums.totalCount === 0 ? qsTr("Albums appear once your music folder is scanned.")
                                                  : qsTr("No album matches “%1”.").arg(library.albums.filter)
    }
}

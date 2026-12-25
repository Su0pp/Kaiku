import QtQuick

Item {
    id: root
    property var app

    CardGrid {
        id: artistGrid
        objectName: "artistGrid"
        anchors.fill: parent
        anchors.rightMargin: alpha.active ? alpha.width - 4 : 0 // room for the A-Z strip
        app: root.app
        model: library.artists
        visible: count > 0
        delegate: AlbumCard {
            side: GridView.view.cellWidth
            coverTrackId: model.coverTrackId
            artist: model.artistKey
            title: model.name
            subtitle: Theme.releases(model.albumCount, model.singleCount)
            circle: true
            fallbackIcon: "person"
            showPlay: true
            onClicked: root.app.showArtist(model.artistKey)
            onPlayClicked: root.app.playArtist(model.artistKey)
        }
    }
    AlphaScroller {
        id: alpha
        objectName: "artistsAlpha"
        view: artistGrid
        bottomSpace: root.app ? root.app.barSpace : 0
        function refresh() { runs = library.artists.letterIndex() }
        Component.onCompleted: refresh()
        Connections {
            target: library.artists
            function onModelReset() { alpha.refresh() }
        }
    }
    EmptyState {
        anchors.centerIn: parent
        visible: library.artists.count === 0
        icon: library.artists.totalCount === 0 ? "person" : "search"
        title: library.artists.totalCount === 0 ? qsTr("No artists yet") : qsTr("No matches")
        subtitle: library.artists.totalCount === 0 ? qsTr("Artists appear once your music folder is scanned.")
                                                   : qsTr("No artist matches “%1”.").arg(library.artists.filter)
    }
}

import QtQuick
import Kaiku.Native

Item {
    id: root
    property var app

    CardGrid {
        id: artistGrid
        objectName: "artistGrid"
        anchors.fill: parent
        anchors.rightMargin: alpha.active ? alpha.width - 4 : 0 // room for the A-Z strip
        app: root.app
        model: Library.artists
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
        function refresh() { runs = Library.artists.letterIndex() }
        Component.onCompleted: refresh()
        Connections {
            target: Library.artists
            function onModelReset() { alpha.refresh() }
        }
    }
    EmptyState {
        anchors.centerIn: parent
        visible: Library.artists.count === 0
        icon: Library.artists.totalCount === 0 ? "person" : "search"
        title: Library.artists.totalCount === 0 ? qsTr("No artists yet") : qsTr("No matches")
        subtitle: Library.artists.totalCount === 0 ? qsTr("Artists appear once your music folder is scanned.")
                                                   : qsTr("No artist matches “%1”.").arg(Library.artists.filter)
    }
}

import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

Item {
    id: root
    property var app

    // everything, only the albums, or only the singles (a release with one song)
    Rectangle {
        id: kinds
        objectName: "albumKinds"
        visible: Library.albums.totalCount > 0
        x: 4
        width: kindRow.implicitWidth + 8
        height: 40
        radius: 20
        color: Theme.card
        Row {
            id: kindRow
            anchors.centerIn: parent
            spacing: 2
            Repeater {
                model: [{id: "all", label: qsTr("All")}, {id: "albums", label: qsTr("Albums")}, {id: "singles", label: qsTr("Singles")}]
                delegate: Rectangle {
                    id: seg
                    required property var modelData
                    readonly property bool selected: Library.albums.kind === modelData.id
                    objectName: "albumKind_" + modelData.id
                    width: segLabel.implicitWidth + 32
                    height: 32
                    radius: 16
                    color: selected ? Theme.primaryContainer : segArea.containsMouse ? Theme.cardHigh : "transparent"
                    Label {
                        id: segLabel
                        anchors.centerIn: parent
                        text: seg.modelData.label
                        color: seg.selected ? Theme.text : Theme.textDim
                        font.pixelSize: 13
                        font.weight: seg.selected ? Font.Medium : Font.Normal
                    }
                    MouseArea {
                        id: segArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            Library.albums.kind = seg.modelData.id
                            albumGrid.positionViewAtBeginning()
                        }
                    }
                }
            }
        }
    }

    CardGrid {
        id: albumGrid
        objectName: "albumGrid"
        anchors.fill: parent
        anchors.topMargin: kinds.visible ? kinds.height + 8 : 0
        anchors.rightMargin: alpha.active ? alpha.width - 4 : 0 // room for the A-Z strip
        app: root.app
        model: Library.albums
        visible: count > 0
        delegate: AlbumCard {
            side: GridView.view.cellWidth
            coverTrackId: model.coverTrackId
            title: model.title
            subtitle: (model.single ? qsTr("Single") + " · " : "") + (model.year > 0 ? model.year + " · " : "") + model.artist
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
        function refresh() { runs = Library.albums.letterIndex() }
        Component.onCompleted: refresh()
        Connections {
            target: Library.albums
            function onModelReset() { alpha.refresh() }
        }
    }
    EmptyState {
        anchors.centerIn: parent
        visible: Library.albums.count === 0
        readonly property bool searching: Library.albums.filter.length > 0
        icon: searching ? "search" : "album"
        title: searching ? qsTr("No matches")
               : Library.albums.totalCount === 0 ? qsTr("No albums yet")
               : Library.albums.kind === "singles" ? qsTr("No singles") : qsTr("No albums")
        subtitle: searching ? qsTr("Nothing here matches “%1”.").arg(Library.albums.filter)
                  : Library.albums.totalCount === 0 ? qsTr("Albums appear once your music folder is scanned.")
                  : Library.albums.kind === "singles" ? qsTr("A release with one song is a single.") : qsTr("A release with two songs or more is an album.")
    }
}

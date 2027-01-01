import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// One page for an album, an artist or a playlist: a header, then its songs.
// What it shows comes from library.detail, which Main opens for the route.
Item {
    id: root
    // the cover (or the fields) above the text: only where the window is narrow (a phone held upright)
    readonly property bool narrow: Platform.isMobile && Window.width < 600
    // the room the header's text column has: all of the page's width on a phone held upright, else what the cover leaves
    readonly property real textWidth: Math.max(0, root.width - (narrow ? 0 : 200 + 12 + 24))

    property var app
    property var route: ({type: "", key: ""})   // {type: album|artist|playlist, key}

    readonly property bool isAlbum: route.type === "album"
    readonly property bool isArtist: route.type === "artist"
    readonly property bool isPlaylist: route.type === "playlist"
    readonly property bool isSmart: route.type === "smart"
    readonly property bool isHealth: route.type === "health"
    readonly property bool isFormat: route.type === "format" // all songs of an audio format, from the stats
    readonly property alias list: list

    // Re-read the header details when the library changes underneath us.
    property int rev: 0
    Connections {
        target: Library
        function onPlaylistsChanged() { root.rev++ }
        function onSmartChanged() { root.rev++ }
        function onHealthChanged() { root.rev++ }
    }
    Connections {
        target: Library.detail
        function onCountChanged() { root.rev++ }
    }
    readonly property var info: {
        rev
        if (isAlbum) return Library.albumInfo(route.key)
        if (isArtist) return Library.artistInfo(route.key)
        if (isPlaylist) return Library.playlistInfo(route.key)
        if (isSmart) return Library.smartInfo(route.key)
        if (isHealth) return Library.healthInfo(route.key)
        if (isFormat) return Library.formatInfo(route.key)
        return {found: false}
    }

    // The header grows after it first lays out (the artist's album cards load
    // late), which would leave the view scrolled part-way down it.
    onRouteChanged: {
        list.positionViewAtBeginning()
        if (isArtist) ArtistPictures.visit(route.key) // looks for a picture, if that is turned on
    }
    Connections {
        target: list.headerItem
        function onHeightChanged() {
            if (!list.moving && !list.dragging)
                list.positionViewAtBeginning()
        }
    }

    TrackList {
        id: list
        objectName: "detailList"
        anchors.fill: parent
        app: root.app
        kind: root.route.type
        numbered: root.isAlbum
        playlistId: root.isPlaylist ? Number(root.route.key) : 0
        model: Library.detail
        onRowActivated: (row) => Player.playModel(Library.detail, row)

        header: Column {
            width: list.width
            spacing: 16
            bottomPadding: 12

            GridLayout {
                width: parent.width
                height: root.narrow ? implicitHeight : 216
                columns: root.narrow ? 1 : 2   // a phone held upright: the cover above the text
                columnSpacing: 24
                rowSpacing: 14

                CoverImage {
                    Layout.preferredWidth: root.narrow ? 160 : 200
                    Layout.preferredHeight: root.narrow ? 160 : 200
                    Layout.leftMargin: root.narrow ? 0 : 12
                    Layout.alignment: root.narrow ? Qt.AlignHCenter : Qt.AlignVCenter
                    trackId: root.info.coverTrackId || 0
                    artist: root.isArtist ? root.route.key : ""
                    rounding: root.isArtist ? 0.5 : 0.08
                    pixels: 400
                    fallbackIcon: root.isHealth ? "warning" : root.isFormat ? "note" : root.isPlaylist || root.isSmart ? "playlist" : root.isArtist ? "person" : "album"

                    // choose another picture
                    IconButton {
                        id: pictureButton
                        objectName: "artistPicture"
                        visible: root.isArtist && root.route.key.length > 0
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        implicitWidth: 44
                        implicitHeight: 44
                        icon: "image"
                        color: Theme.card
                        border.width: 1
                        border.color: Theme.outline
                        onClicked: root.app.artistPicture(root.route.key, pictureButton)
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0   // a long list of artists must not make the text (and the whole header) wider than the page
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 4

                    Label {
                        objectName: "detailKind"
                        text: root.isAlbum ? (root.info.trackCount === 1 ? qsTr("SINGLE") : qsTr("ALBUM")) : root.isArtist ? qsTr("ARTIST") : root.isSmart ? qsTr("SMART PLAYLIST") : root.isHealth ? qsTr("LIBRARY HEALTH") : root.isFormat ? qsTr("AUDIO FORMAT") : qsTr("PLAYLIST")
                        color: Theme.textMuted
                        font.pixelSize: 12
                        font.letterSpacing: 1.2
                        font.weight: Font.Medium
                    }
                    Label {
                        objectName: "detailTitle"
                        Layout.fillWidth: true
                        text: (root.isArtist || root.isPlaylist || root.isSmart || root.isHealth || root.isFormat ? root.info.name : root.info.title) || ""
                        color: Theme.text
                        font.pixelSize: Platform.isMobile ? 26 : 34
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }
                    // album: artist (a link when it is one artist) · year · songs · length
                    RowLayout {
                        id: albumLine
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: 0
                        Layout.maximumWidth: root.textWidth   // however many artists there are, the line stays in the page
                        spacing: 0
                        visible: root.isAlbum

                        // each artist is its own link; the names take the room they want and the
                        // rest of the line gets what is left (the names keep at least a third)
                        ArtistLinks {
                            id: artistLink
                            objectName: "albumArtists"
                            names: root.info.artistNames || []
                            fallback: root.info.artist || ""
                            color: Theme.textDim
                            hoverColor: Theme.primary
                            pixelSize: 15
                            Layout.preferredWidth: Math.ceil(naturalWidth) + 2
                            Layout.minimumWidth: Math.min(Layout.preferredWidth, albumLine.width / 3)
                            Layout.maximumWidth: Math.max(root.textWidth / 3, root.textWidth - 150)   // the rest of the line (year, songs) keeps a little room
                            onArtistClicked: (name) => root.app.showArtist(name)
                        }
                        Label {
                            Layout.fillWidth: true
                            text: " · " + (root.info.year > 0 ? root.info.year + " · " : "")
                                  + Theme.songs(root.info.trackCount || 0) + " · " + Theme.fmtLong(root.info.duration || 0)
                            color: Theme.textMuted
                            font.pixelSize: 15
                            elide: Text.ElideRight
                        }
                    }
                    Label {
                        visible: !root.isAlbum
                        Layout.fillWidth: true
                        text: root.isArtist
                              ? Theme.releases(root.info.albumCount || 0, root.info.singleCount || 0)
                                + " · " + Theme.songs(root.info.trackCount || 0)
                              : Theme.songs(root.info.trackCount || 0) + " · " + Theme.fmtLong(root.info.duration || 0)
                        color: Theme.textMuted
                        font.pixelSize: 15
                        elide: Text.ElideRight
                    }

                    // who took the photo: its licence asks for that
                    Label {
                        id: credit
                        objectName: "artistCredit"
                        readonly property var picture: { ArtistPictures.revision; return root.isArtist ? ArtistPictures.info(root.route.key) : ({}) }
                        visible: root.isArtist && text.length > 0
                        Layout.fillWidth: true
                        text: ArtistPictures.current === root.route.key && root.isArtist ? qsTr("Looking for a picture…")
                              : (picture.credit || "").length > 0 ? qsTr("Picture: %1").arg(picture.credit) : ""
                        color: creditArea.containsMouse ? Theme.primary : Theme.textMuted
                        font.pixelSize: 12
                        elide: Text.ElideRight
                        MouseArea {
                            id: creditArea
                            anchors.fill: parent
                            enabled: (credit.picture.page || "").length > 0
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: Qt.openUrlExternally(credit.picture.page)
                        }
                    }
                    Label {
                        objectName: "healthHint"
                        visible: (root.isHealth || root.isFormat) && text.length > 0
                        Layout.fillWidth: true
                        text: root.info.hint || ""
                        color: Theme.textMuted
                        font.pixelSize: 13
                        wrapMode: Text.WordWrap
                        maximumLineCount: 2
                        elide: Text.ElideRight
                    }
                    Label {
                        objectName: "smartDescription"
                        visible: root.isSmart
                        Layout.fillWidth: true
                        text: root.info.builtin ? (root.info.description || "")
                              : (root.info.matchAll ? qsTr("Songs that match all of %1 rules").arg((root.info.rules || []).length)
                                                    : qsTr("Songs that match any of %1 rules").arg((root.info.rules || []).length))
                        color: Theme.textMuted
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }

                    RowLayout {
                        Layout.topMargin: 14
                        Layout.fillWidth: Platform.isMobile   // a phone: the buttons use the width
                        Layout.minimumWidth: 0
                        Layout.preferredWidth: 0
                        Layout.maximumWidth: root.textWidth
                        spacing: 10

                        PillButton {
                            objectName: "detailPlay"
                            Layout.fillWidth: Platform.isMobile
                            Layout.preferredWidth: Platform.isMobile ? 100 : -1
                            icon: "play"
                            text: qsTr("Play")
                            enabled: Library.detail.count > 0
                            onClicked: Player.playModel(Library.detail, 0)
                        }
                        PillButton {
                            objectName: "detailShuffle"
                            Layout.fillWidth: Platform.isMobile
                            Layout.preferredWidth: Platform.isMobile ? 100 : -1
                            icon: "shuffle"
                            text: qsTr("Shuffle")
                            filled: false
                            enabled: Library.detail.count > 0
                            onClicked: Player.shuffleModel(Library.detail)
                        }
                        IconButton {
                            id: moreButton
                            objectName: "detailMore"
                            implicitWidth: 44
                            implicitHeight: 44
                            icon: "more"
                            enabled: Library.detail.count > 0
                            onClicked: root.app.trackMenu.openFor({kind: "collection", model: Library.detail,
                                                                                // a phone: save / rename / edit / delete live in this menu
                                                                                manage: !Platform.isMobile ? ""
                                                                                        : root.isPlaylist ? "playlist"
                                                                                        : root.isSmart && !root.info.builtin ? "smart" : "",
                                                                                manageKey: root.route.key, manageName: root.info.name || "",
                                                                                title: (root.isArtist || root.isPlaylist || root.isSmart || root.isHealth || root.isFormat ? root.info.name : root.info.title) || ""},
                                                                               moreButton, width / 2, height)
                        }
                        IconButton {
                            objectName: "smartEdit"
                            visible: !Platform.isMobile && root.isSmart && !root.info.builtin
                            implicitWidth: 44
                            implicitHeight: 44
                            icon: "edit"
                            onClicked: root.app.editSmart(root.route.key)
                        }
                        IconButton {
                            objectName: "smartDelete"
                            visible: !Platform.isMobile && root.isSmart && !root.info.builtin
                            implicitWidth: 44
                            implicitHeight: 44
                            icon: "delete"
                            onClicked: root.app.deleteSmart(root.route.key, root.info.name)
                        }
                        IconButton {
                            objectName: "playlistExport"
                            visible: !Platform.isMobile && root.isPlaylist
                            implicitWidth: 44
                            implicitHeight: 44
                            icon: "download"
                            onClicked: root.app.exportPlaylist(Number(root.route.key), root.info.name)
                        }
                        IconButton {
                            objectName: "playlistRename"
                            visible: !Platform.isMobile && root.isPlaylist
                            implicitWidth: 44
                            implicitHeight: 44
                            icon: "edit"
                            onClicked: root.app.renamePlaylist(Number(root.route.key), root.info.name)
                        }
                        IconButton {
                            objectName: "playlistDelete"
                            visible: !Platform.isMobile && root.isPlaylist
                            implicitWidth: 44
                            implicitHeight: 44
                            icon: "delete"
                            onClicked: root.app.deletePlaylist(Number(root.route.key), root.info.name)
                        }
                    }
                }
            }

            // artist: their albums, then their singles, each as a wrapping row of cards
            Repeater {
                model: root.isArtist ? [{singles: false, title: qsTr("Albums")}, {singles: true, title: qsTr("Singles")}] : []
                delegate: Column {
                    id: releases
                    required property var modelData
                    readonly property int amount: modelData.singles ? (root.info.singleCount || 0)
                                                                    : (root.info.albumCount || 0) - (root.info.singleCount || 0)
                    objectName: modelData.singles ? "artistSingles" : "artistAlbums"
                    visible: amount > 0
                    width: list.width
                    spacing: 16

                    Label {
                        leftPadding: 12
                        text: releases.modelData.title
                        color: Theme.text
                        font.pixelSize: 20
                        font.weight: Font.Medium
                    }
                    Flow {
                        width: parent.width
                        Repeater {
                            model: Library.artistAlbums
                            delegate: AlbumCard {
                                visible: model.single === releases.modelData.singles
                                side: Math.floor(list.width / Math.max(2, Math.floor(list.width / 190)))
                                coverTrackId: model.coverTrackId
                                title: model.title
                                subtitle: (model.year > 0 ? model.year + (model.single ? "" : " · ") : "")
                                          + (model.single ? (model.year > 0 ? "" : qsTr("Single")) : Theme.songs(model.trackCount))
                                onClicked: root.app.showAlbum(model.albumKey)
                            }
                        }
                    }
                }
            }
            Label {
                visible: root.isArtist
                leftPadding: 12
                topPadding: 8
                text: qsTr("Songs")
                color: Theme.text
                font.pixelSize: 20
                font.weight: Font.Medium
            }
        }
    }

    EmptyState {
        anchors.horizontalCenter: parent.horizontalCenter
        y: 330
        visible: root.isPlaylist && Library.detail.totalCount === 0
        icon: "playlist"
        title: qsTr("This playlist is empty")
        subtitle: qsTr("Choose “Add to playlist” on any song to put it here.")
    }
}

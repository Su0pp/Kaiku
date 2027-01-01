import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// One search box for everything (Ctrl+K): songs, albums, artists and playlists.
// Up / Down choose, Enter opens (a song starts playing), Escape closes.
Popup {
    id: root

    property var app
    property var results: ({count: 0})
    // the rows of the list: headers and results, in order
    property var entries: []
    property int cur: -1        // index in entries of the chosen result

    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: Math.round(Math.min(110, parent.height * 0.12))
    width: Math.min(640, parent.width - 48)
    height: Math.min(560, parent.height - y - 24)
    modal: true
    dim: true
    focus: true
    padding: 16
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.45)
    }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    function openIt() {
        box.text = ""
        refresh()
        LyricsIndex.refresh() // reads new and changed lyrics in the background
        open()
        box.forceActiveFocus()
    }

    // lyrics that were just read may have what was typed
    Connections {
        target: LyricsIndex
        function onChanged() {
            if (root.opened && !LyricsIndex.building && box.text.trim().length > 0)
                root.refresh(true)
        }
    }

    // keep: stay on the chosen result
    function refresh(keep) {
        const chosen = keep && entries[cur] ? JSON.stringify(entries[cur]) : ""
        const q = box.text.trim()
        results = q.length > 0 ? Library.globalSearch(q, 5) : ({count: 0})
        const out = []
        const add = (kind, title, list) => {
            if (!list || list.length === 0)
                return
            out.push({kind: "header", title: title})
            for (const r of list)
                out.push(Object.assign({kind: kind}, r))
        }
        add("song", qsTr("Songs"), results.songs)
        add("album", qsTr("Albums"), results.albums)
        add("artist", qsTr("Artists"), results.artists)
        add("playlist", qsTr("Playlists"), results.playlists)
        add("lyric", qsTr("Lyrics"), q.length > 0 ? LyricsIndex.search(q, 5) : [])
        entries = out
        cur = chosen.length > 0 ? out.findIndex(e => JSON.stringify(e) === chosen) : -1
        if (cur < 0)
            move(1)
    }

    // the next result in that direction (headers are skipped)
    function move(step) {
        if (entries.length === 0) {
            cur = -1
            return
        }
        let i = cur
        for (let n = 0; n < entries.length; ++n) {
            i += step
            if (i < 0)
                i = entries.length - 1
            if (i >= entries.length)
                i = 0
            if (entries[i].kind !== "header") {
                cur = i
                list.positionViewAtIndex(i, ListView.Contain)
                return
            }
        }
    }

    function activate(i) {
        const e = entries[i]
        if (!e || e.kind === "header")
            return
        close()
        if (e.kind === "song" || e.kind === "lyric")
            Player.playIds([e.id], 0)
        else if (e.kind === "album")
            app.showAlbum(e.key)
        else if (e.kind === "artist")
            app.showArtist(e.key)
        else if (e.kind === "playlist")
            app.showPlaylist(e.id)
    }

    contentItem: ColumnLayout {
        spacing: 10

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 48
            radius: 24
            color: Theme.surface
            border.width: 2
            border.color: box.activeFocus ? Theme.primary : "transparent"

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 18
                anchors.rightMargin: 12
                spacing: 10
                Icon {
                    name: "search"
                    color: Theme.textMuted
                    size: 22
                }
                TextField {
                    id: box
                    objectName: "gsInput"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    placeholderText: app && app.compact ? qsTr("Search everything") : qsTr("Search songs, albums, artists, playlists and lyrics")
                    placeholderTextColor: Theme.textMuted
                    color: Theme.text
                    font.pixelSize: 16
                    verticalAlignment: TextInput.AlignVCenter
                    selectByMouse: true
                    background: null
                    onTextChanged: root.refresh()
                    Keys.onDownPressed: root.move(1)
                    Keys.onUpPressed: root.move(-1)
                    Keys.onReturnPressed: root.activate(root.cur)
                    Keys.onEnterPressed: root.activate(root.cur)
                }
            }
        }

        Label {
            objectName: "gsMessage"
            Layout.fillWidth: true
            Layout.fillHeight: true   // takes the room the list would have, so the search box stays at the top
            Layout.topMargin: 14
            visible: root.entries.length === 0
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignTop
            color: Theme.textMuted
            font.pixelSize: 14
            text: box.text.trim().length === 0 ? qsTr("Type to search your whole library")
                                               : qsTr("Nothing found for “%1”").arg(box.text.trim())
        }

        ListView {
            id: list
            objectName: "gsList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.entries.length > 0
            clip: true
            model: root.entries
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}

            delegate: Item {
                id: row
                required property int index
                required property var modelData
                readonly property bool header: modelData.kind === "header"
                readonly property bool chosen: index === root.cur
                width: ListView.view.width
                height: header ? 34 : 56

                Label {
                    visible: row.header
                    anchors.left: parent.left
                    anchors.leftMargin: 8
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 6
                    objectName: "gsHeader"
                    text: row.header ? row.modelData.title : ""
                    color: Theme.textMuted
                    font.pixelSize: 12
                    font.letterSpacing: 1.2
                    font.weight: Font.Medium
                }

                Rectangle {
                    visible: !row.header
                    objectName: "gsResult"
                    property var entry: row.modelData
                    anchors.fill: parent
                    anchors.topMargin: 1
                    anchors.bottomMargin: 1
                    radius: 14
                    color: row.chosen ? Theme.alpha(Theme.primary, 0.16) : (hover.containsMouse ? Theme.alpha(Theme.text, 0.06) : "transparent")

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 8
                        anchors.rightMargin: 12
                        spacing: 12
                        CoverImage {
                            Layout.preferredWidth: 40
                            Layout.preferredHeight: 40
                            trackId: row.header ? 0 : (row.modelData.kind === "song" || row.modelData.kind === "lyric" ? row.modelData.id : (row.modelData.coverTrackId || 0))
                            artist: row.modelData.kind === "artist" ? row.modelData.key || "" : ""
                            rounding: row.modelData.kind === "artist" ? 0.5 : 0.16
                            pixels: 96
                            fallbackIcon: row.modelData.kind === "artist" ? "person" : row.modelData.kind === "playlist" ? "playlist"
                                        : row.modelData.kind === "album" ? "album" : "note"
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            Label {
                                Layout.fillWidth: true
                                text: row.header ? "" : (row.modelData.title || row.modelData.name || "")
                                color: Theme.text
                                font.pixelSize: 15
                                elide: Text.ElideRight
                            }
                            Label {
                                Layout.fillWidth: true
                                color: Theme.textMuted
                                font.pixelSize: 12
                                elide: Text.ElideRight
                                text: {
                                    const e = row.modelData
                                    if (e.kind === "lyric")
                                        return "“" + e.line + "” · " + e.artist
                                    if (e.kind === "song")
                                        return e.artist + (e.album ? " · " + e.album : "")
                                    if (e.kind === "album")
                                        return e.artist + (e.year > 0 ? " · " + e.year : "")
                                    if (e.kind === "artist")
                                        return Theme.songs(e.trackCount || 0)
                                    if (e.kind === "playlist")
                                        return Theme.songs(e.trackCount || 0)
                                    return ""
                                }
                            }
                        }
                        Label {
                            text: row.header ? "" : (row.modelData.kind === "song" || row.modelData.kind === "lyric" ? qsTr("Play") : qsTr("Open"))
                            visible: row.chosen
                            color: Theme.primary
                            font.pixelSize: 12
                        }
                    }
                    MouseArea {
                        id: hover
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.activate(row.index)
                    }
                }
            }
        }

        Label {
            objectName: "gsReading"
            Layout.fillWidth: true
            visible: LyricsIndex.building && box.text.trim().length > 0 && LyricsIndex.progress > 0 && LyricsIndex.progress < 100
            horizontalAlignment: Text.AlignHCenter
            color: Theme.textMuted
            font.pixelSize: 12
            text: qsTr("Reading your lyrics to search them… %1%").arg(LyricsIndex.progress)
        }
    }
}

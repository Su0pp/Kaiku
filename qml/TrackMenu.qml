import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The "…" / right-click menu for tracks, plus the playlist picker it leads to.
//
// openFor({kind, trackId, row, playlistId, count, model}, item, x, y)
//   kind: songs | album | artist | playlist | queue  -> actions for one track
//         collection                                  -> actions for ctx.model (a whole album, playlist, …)
//           + manage: "playlist" | "smart" (with manageKey, manageName): also save / rename / edit / delete it
SheetPopup {
    id: root

    property var ctx: ({})
    readonly property bool single: ctx.kind !== "collection"
    // artists to offer "Go to …" for (on an artist's page: the others, not that artist)
    property var goArtists: []
    // what the sheet's header shows (a song, or the album / playlist the menu is for)
    property string headTitle
    property string headSubtitle
    property int headCover: 0

    function openFor(context, item, px, py) {
        ctx = context
        let names = context.kind === "collection" ? [] : Library.artistsOf(context.trackId)
        if (context.kind === "artist" && app.route.type === "artist")
            names = names.filter(n => n !== app.route.key)
        goArtists = names
        headTitle = context.title || ""
        headSubtitle = context.subtitle || ""
        if (context.kind === "collection") {
            const ids = context.model.trackIds()
            headCover = ids.length > 0 ? ids[0] : 0
        } else {
            headCover = context.trackId
        }
        anchorPoint = item.mapToItem(Overlay.overlay, px, py)
        place()
        open()
    }

    // Close, then ask which playlist; `done(id)` runs with the chosen one.
    function choosePlaylist(done) {
        const px = x, py = y
        close()
        app.picker.choose(px, py, done, headTitle)
    }

    contentItem: ColumnLayout {
        spacing: 0

        // the phone's sheet says what it is about
        RowLayout {
            visible: root.sheet && root.headTitle.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 8
            Layout.rightMargin: 8
            Layout.bottomMargin: 10
            spacing: 14

            CoverImage {
                Layout.preferredWidth: 52
                Layout.preferredHeight: 52
                trackId: root.headCover
                pixels: 128
                rounding: 0.14
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    text: root.headTitle
                    color: Theme.text
                    font.pixelSize: 17
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: root.headSubtitle
                    color: Theme.textMuted
                    font.pixelSize: 14
                    elide: Text.ElideRight
                }
            }
        }
        Rectangle {
            visible: root.sheet && root.headTitle.length > 0
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            Layout.bottomMargin: 4
            color: Theme.outline
        }

        // the entries scroll when there are more than the window has room for
        Flickable {
            id: scroller
            objectName: "menuScroll"
            Layout.fillWidth: true
            Layout.preferredHeight: !root.sheet ? entries.implicitHeight
                                    : Math.min(entries.implicitHeight,
                                               Math.max(120, (root.parent ? root.parent.height : 800) * 0.78 - 130))
            contentWidth: width
            contentHeight: entries.implicitHeight
            clip: root.sheet
            boundsBehavior: Flickable.StopAtBounds
            interactive: contentHeight > height

        ColumnLayout {
        id: entries
        width: scroller.width
        spacing: 0

        MenuEntry {
            Layout.fillWidth: true
            icon: "play"
            text: qsTr("Play next")
            onTriggered: {
                root.close()
                root.single ? Player.playNextIds([root.ctx.trackId]) : Player.playNextModel(root.ctx.model)
            }
        }
        MenuEntry {
            Layout.fillWidth: true
            icon: "addQueue"
            text: qsTr("Add to queue")
            onTriggered: {
                root.close()
                root.single ? Player.enqueueIds([root.ctx.trackId]) : Player.enqueueModel(root.ctx.model)
            }
        }
        // the same on a paired device. (In a Column of its own: rows straight in a layout that change while the menu is
        // closed can crash it, Qt 6.4)
        Column {
            Layout.fillWidth: true
            visible: thereRows.count > 0
            Repeater {
                id: thereRows
                model: DeviceSync.devices.filter(d => d.paired)
                delegate: Column {
                    id: there
                    required property var modelData
                    required property int index
                    width: parent ? parent.width : 0
                    function send(add) {
                        const c = root.ctx, single = root.single, to = modelData.id
                        root.close()
                        // a song in a list brings the list along, as when it is clicked
                        const all = !single ? c.model.trackIds() : !add && c.rows ? c.rows.trackIds() : [c.trackId]
                        const at = single ? all.findIndex(id => id === c.trackId) : 0
                        if (at < 0) DeviceRemote.playThere(to, [c.trackId], 0, add, true)
                        else DeviceRemote.playThere(to, all, single && all[c.row] === c.trackId ? c.row : at, add, single)
                    }
                    MenuEntry {
                        objectName: "menuPlayThere_" + there.index
                        width: parent.width
                        icon: "devices"
                        text: qsTr("Play on %1").arg(there.modelData.name)
                        onTriggered: there.send(false)
                    }
                    MenuEntry {
                        objectName: "menuQueueThere_" + there.index
                        width: parent.width
                        icon: "addQueue"
                        text: qsTr("Queue on %1").arg(there.modelData.name)
                        onTriggered: there.send(true)
                    }
                }
            }
        }
        // the playlist itself (the phone's page keeps these buttons here)
        MenuEntry {
            objectName: "menuPlaylistRename"
            Layout.fillWidth: true
            visible: root.ctx.manage === "playlist"
            icon: "edit"
            text: qsTr("Rename playlist…")
            onTriggered: {
                const c = root.ctx
                root.close()
                root.app.renamePlaylist(Number(c.manageKey), c.manageName)
            }
        }
        MenuEntry {
            objectName: "menuPlaylistSave"
            Layout.fillWidth: true
            visible: root.ctx.manage === "playlist"
            icon: "download"
            text: qsTr("Save as file…")
            onTriggered: {
                const c = root.ctx
                root.close()
                root.app.exportPlaylist(Number(c.manageKey), c.manageName)
            }
        }
        MenuEntry {
            objectName: "menuSmartEdit"
            Layout.fillWidth: true
            visible: root.ctx.manage === "smart"
            icon: "edit"
            text: qsTr("Edit smart playlist…")
            onTriggered: {
                const c = root.ctx
                root.close()
                root.app.editSmart(c.manageKey)
            }
        }
        MenuEntry {
            Layout.fillWidth: true
            icon: "playlist"
            text: qsTr("Add to playlist…")
            onTriggered: {
                const c = root.ctx
                root.choosePlaylist(id => c.kind === "collection"
                                    ? Library.addModelToPlaylist(id, c.model)
                                    : Library.addToPlaylist(id, [c.trackId]))
            }
        }

        MenuEntry {
            objectName: "menuFavorite"
            Layout.fillWidth: true
            visible: root.single
            // library.favoritesRevision: re-ask when the favorites change
            readonly property bool favorite: Library.favoritesRevision >= 0 && root.single
                                             && root.ctx.trackId !== undefined
                                             && Library.isFavorite(root.ctx.trackId)
            icon: favorite ? "heartFilled" : "heart"
            text: favorite ? qsTr("Remove from favorites") : qsTr("Add to favorites")
            onTriggered: {
                root.close()
                Library.toggleFavorite(root.ctx.trackId)
            }
        }
        MenuEntry {
            objectName: "menuInstrumental"
            Layout.fillWidth: true
            readonly property var ids: root.single ? [root.ctx.trackId] : root.ctx.model.trackIds()
            // library.instrumentalRevision: re-ask when the marks change
            readonly property bool marked: Library.instrumentalRevision >= 0 && Library.allInstrumental(ids)
            icon: "note"
            text: marked ? qsTr("Not instrumental") : qsTr("Mark as instrumental")
            onTriggered: {
                const list = ids
                root.close()
                Library.setInstrumental(list, !marked)
            }
        }
        MenuEntry {
            Layout.fillWidth: true
            visible: root.single && root.ctx.kind !== "album"
            icon: "album"
            text: qsTr("Go to album")
            onTriggered: {
                root.close()
                root.app.showAlbum(Library.albumKeyOf(root.ctx.trackId))
            }
        }
        MenuEntry {
            objectName: "menuMatch"
            Layout.fillWidth: true
            visible: AppSettings.musicBrainz
            icon: "search"
            text: qsTr("Match on MusicBrainz…")
            onTriggered: {
                const ids = root.single ? [root.ctx.trackId] : root.ctx.model.trackIds()
                root.close()
                root.app.matchTags(ids)
            }
        }
        MenuEntry {
            objectName: "menuShare"
            Layout.fillWidth: true
            visible: Platform.canShare
            icon: "share"
            text: qsTr("Share…")
            onTriggered: {
                const ids = root.single ? [root.ctx.trackId] : root.ctx.model.trackIds()
                root.close()
                Platform.shareFiles(Library.pathsForIds(ids))
            }
        }
        MenuEntry {
            objectName: "menuSend"
            Layout.fillWidth: true
            visible: DeviceSync.hasPaired
            icon: "send"
            text: qsTr("Send to another device…")
            onTriggered: {
                const ids = root.single ? [root.ctx.trackId] : root.ctx.model.trackIds()
                const title = root.headTitle
                root.close()
                root.app.sendMusic(ids, title)
            }
        }
        MenuEntry {
            objectName: "menuConvert"
            Layout.fillWidth: true
            icon: "convert"
            text: qsTr("Convert…")
            onTriggered: {
                const ids = root.single ? [root.ctx.trackId] : root.ctx.model.trackIds()
                const title = root.headTitle
                root.close()
                root.app.convertSongs(ids, title)
            }
        }
        MenuEntry {
            objectName: "menuRename"
            Layout.fillWidth: true
            icon: "folder"
            text: qsTr("Rename files…")
            onTriggered: {
                const ids = root.single ? [root.ctx.trackId] : root.ctx.model.trackIds()
                root.close()
                root.app.renameFiles(ids)
            }
        }
        MenuEntry {
            objectName: "menuGain"
            Layout.fillWidth: true
            icon: "volume"
            text: qsTr("Measure loudness (ReplayGain)")
            onTriggered: {
                const ids = root.single ? [root.ctx.trackId] : root.ctx.model.trackIds()
                root.close()
                root.app.measureLoudness(ids)
            }
        }
        MenuEntry {
            objectName: "menuEditTags"
            Layout.fillWidth: true
            icon: "edit"
            text: qsTr("Edit tags…")
            onTriggered: {
                const ids = root.single ? [root.ctx.trackId] : root.ctx.model.trackIds()
                root.close()
                root.app.editTags(ids)
            }
        }

        // one line per credited artist
        Column { // (not straight in the layout: rows that change while hidden can crash it, Qt 6.4)
            Layout.fillWidth: true
            visible: artistRows.count > 0
            spacing: 0
            Repeater {
                id: artistRows
                model: root.goArtists
                delegate: MenuEntry {
                    required property string modelData
                    width: parent ? parent.width : 0
                    icon: "person"
                    text: root.goArtists.length > 1 ? qsTr("Go to %1").arg(modelData) : qsTr("Go to artist")
                    onTriggered: {
                        root.close()
                        root.app.showArtist(modelData)
                    }
                }
            }
        }

        MenuEntry {
            Layout.fillWidth: true
            visible: root.ctx.kind === "playlist"
            enabled: root.ctx.row > 0
            icon: "arrowUp"
            text: qsTr("Move up")
            onTriggered: {
                root.close()
                Library.movePlaylistTrack(root.ctx.playlistId, root.ctx.row, root.ctx.row - 1)
            }
        }
        MenuEntry {
            Layout.fillWidth: true
            visible: root.ctx.kind === "playlist"
            enabled: root.ctx.row < root.ctx.count - 1
            icon: "arrowDown"
            text: qsTr("Move down")
            onTriggered: {
                root.close()
                Library.movePlaylistTrack(root.ctx.playlistId, root.ctx.row, root.ctx.row + 1)
            }
        }
        MenuEntry {
            Layout.fillWidth: true
            visible: root.ctx.kind === "playlist"
            icon: "delete"
            danger: true
            text: qsTr("Remove from playlist")
            onTriggered: {
                root.close()
                Library.removeFromPlaylist(root.ctx.playlistId, root.ctx.row)
            }
        }
        MenuEntry {
            Layout.fillWidth: true
            visible: root.ctx.kind === "queue"
            icon: "delete"
            danger: true
            text: qsTr("Remove from queue")
            onTriggered: {
                root.close()
                Player.removeFromQueue(root.ctx.row)
            }
        }
        // last of all: the playlist itself
        MenuEntry {
            objectName: "menuPlaylistDelete"
            Layout.fillWidth: true
            visible: root.ctx.manage === "playlist" || root.ctx.manage === "smart"
            icon: "delete"
            danger: true
            text: root.ctx.manage === "smart" ? qsTr("Delete smart playlist") : qsTr("Delete playlist")
            onTriggered: {
                const c = root.ctx
                root.close()
                c.manage === "smart" ? root.app.deleteSmart(c.manageKey, c.manageName)
                                     : root.app.deletePlaylist(Number(c.manageKey), c.manageName)
            }
        }
        }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

// A scrolling list of tracks from any TrackModel. Used by every page that
// lists songs; `kind` tells the context menu which actions make sense.
ListView {
    id: list

    property var app
    property string kind: "songs"      // songs | album | artist | playlist | queue
    property bool numbered: false
    property real playlistId: 0
    property bool queueHeadings: false  // queue panel: "Now playing" / "Next up" titles, played rows dimmed

    signal rowActivated(int row)

    // --- selecting several songs (phone) ---------------------------------------------
    // A long press on a song starts it, a tap then adds or removes a song. The bar on top (SelectionBar)
    // works on selectedIds(). Only one list at a time is being selected: app.selectionList.
    property var selection: ({})
    readonly property int selectedCount: { const s = selection; return Object.keys(s).length }
    readonly property bool selecting: !!app && app.selectionList === list
    readonly property bool selectable: Platform.isMobile && kind !== "queue" && !!app
    function beginSelection(id) {
        if (!selectable) return
        if (app.selectionList && app.selectionList !== list)
            app.endSelection()
        app.selectionList = list
        selection = ({})
        toggleSelected(id)
    }
    function toggleSelected(id) {
        const s = Object.assign({}, selection)
        if (s[id]) delete s[id]
        else s[id] = true
        selection = s
    }
    function selectAll() {
        const s = {}
        for (const id of model.trackIds())
            s[id] = true
        selection = s
    }
    function selectedIds() {
        const out = []
        const s = selection
        for (const id of model.trackIds())
            if (s[id]) out.push(id)
        return out
    }
    function clearSelection() { selection = ({}) }

    // --- drag and drop ---------------------------------------------------------
    // The queue and your playlists take songs, and reorder by dragging a row.
    // dropRow: the line shows in front of this row (count: after the last one), -1: no line
    readonly property bool droppable: kind === "queue" || (kind === "playlist" && playlistId > 0)
    property int dropRow: -1
    property bool dndFull: false         // live while the full-screen player is open
    function dndAccepts(dnd) { return droppable }
    function dndOver(dnd, x, y) {
        const cy = y + contentY
        const i = indexAt(width / 2, cy)
        if (i < 0) {
            dropRow = cy < contentHeight / 2 ? 0 : count
            return
        }
        const it = itemAtIndex(i)
        if (!it) {
            dropRow = i
            return
        }
        const mid = it.y + it.headingHeight + (it.height - it.headingHeight) / 2
        dropRow = cy < mid ? i : i + 1
    }
    function dndLeave() { dropRow = -1 }
    function dndDrop(dnd, x, y) {
        dndOver(dnd, x, y)
        const r = dropRow
        dropRow = -1
        if (r < 0)
            return
        const mine = dnd.kind === kind && (kind === "queue" || dnd.playlistId === playlistId)
        if (kind === "queue") {
            if (mine) Player.moveInQueue(dnd.row, r > dnd.row ? r - 1 : r)
            else Player.insertIdsAt(dnd.ids, r)
        } else {
            if (mine) Library.movePlaylistTrack(playlistId, dnd.row, r > dnd.row ? r - 1 : r)
            else Library.insertIntoPlaylist(playlistId, dnd.ids, r)
        }
    }
    Component.onCompleted: if (app && app.dnd) app.dnd.register(list)
    Component.onDestruction: {
        if (app && app.dnd) app.dnd.unregister(list)
        if (app && app.selectionList === list) app.selectionList = null
    }

    // the line that shows where the song will land
    Rectangle {
        objectName: "dropLine"
        z: 5
        visible: list.dropRow >= 0 && list.droppable
        width: list.width - 24
        x: 12
        height: 3
        radius: 2
        color: Theme.primary
        y: {
            list.contentY; list.contentHeight
            const n = list.count
            if (list.dropRow < 0 || n === 0)
                return 0
            if (list.dropRow >= n) {
                const last = list.itemAtIndex(n - 1)
                return last ? last.y + last.height - list.contentY - 2 : list.height - 4
            }
            const it = list.itemAtIndex(list.dropRow)
            return it ? it.y + it.headingHeight - list.contentY : 0
        }
    }
    // near the top or bottom edge a drag scrolls the list
    Timer {
        interval: 30
        repeat: true
        running: list.droppable && list.app && list.app.dnd && list.app.dnd.active && list.app.dnd.hover === list
        onTriggered: {
            const y = list.mapFromItem(null, list.app.dnd.sx, list.app.dnd.sy).y
            const zone = 48
            const step = y < zone ? -Math.ceil((zone - y) / 3) : y > list.height - zone ? Math.ceil((y - (list.height - zone)) / 3) : 0
            if (step !== 0) {
                const lo = list.originY
                const hi = Math.max(lo, lo + list.contentHeight - list.height)
                list.contentY = Math.max(lo, Math.min(hi, list.contentY + step))
                list.dndOver(list.app.dnd, list.mapFromItem(null, list.app.dnd.sx, list.app.dnd.sy).x, y)
            }
        }
    }

    clip: true
    currentIndex: -1
    reuseItems: true
    boundsBehavior: Flickable.StopAtBounds

    ScrollBar.vertical: ScrollBar {
        policy: ScrollBar.AsNeeded
    }
    WheelScroll {
        view: list
    }

    footer: Item {
        width: list.width
        height: list.app ? list.app.barSpace : 100
    }

    delegate: TrackRow {
        id: row
        showAlbum: list.width > 720 && list.kind !== "album"
        numbered: list.numbered
        heading: !list.queueHeadings ? ""
                 : index === Player.queuePosition ? qsTr("Now playing")
                 : index === Player.queuePosition + 1 ? qsTr("Next up") : ""
        dimmed: list.queueHeadings && index < Player.queuePosition
        selecting: list.selecting
        checked: list.selecting && !!list.selection[trackId]
        swipeEnabled: list.selectable && !list.app.sidebarOpen
        onSelectRequested: list.beginSelection(trackId)
        onToggled: list.toggleSelected(trackId)
        onActivated: list.rowActivated(index)
        onArtistRequested: (name) => list.app.showArtist(name)
        onAlbumRequested: list.app.showAlbum(Library.albumKeyOf(trackId))
        onDragBegan: list.app.dnd.begin({ids: [trackId], label: title, kind: list.kind, row: index, playlistId: list.playlistId})
        onDragMoved: (x, y) => list.app.dnd.move(x, y)
        onDragEnded: list.app.dnd.end()
        onMenuRequested: (x, y) => list.app.trackMenu.openFor({
            kind: list.kind, trackId: trackId, row: index,
            playlistId: list.playlistId, count: list.count,
            title: title, subtitle: artist, rows: list.model
        }, row, x, y)
    }

    Keys.onReturnPressed: if (currentIndex >= 0) rowActivated(currentIndex)
    Keys.onEnterPressed: if (currentIndex >= 0) rowActivated(currentIndex)
}

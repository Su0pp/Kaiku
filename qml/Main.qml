import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

ApplicationWindow {
    id: win

    width: 1180
    height: 760
    minimumWidth: compact ? 0 : 900
    minimumHeight: compact ? 0 : 520
    visible: true
    title: player.hasCurrent ? player.title + " — " + player.artist : "Kaiku"
    color: Theme.bg
    // On Android the window reaches under the status bar and the navigation bar (they show the app's colour).
    // Android 15 and newer do that by themselves; this asks Qt to do it on Android 14 and older too.
    // (Qt before 6.9 has no such flag: then this is just a normal window.)
    flags: platform.isAndroid ? (Qt.Window | (Qt.ExpandedClientAreaHint || 0)) : Qt.Window

    font.family: Theme.fontFamily
    font.pixelSize: 14

    // Set by the app when a system tray icon is up: closing then only hides the window
    // (unless the user turned that off in the settings).
    property bool trayUp: false
    // The phone-sized interface: bottom navigation, a slide-out sidebar, a compact player bar.
    readonly property bool compact: platform.isMobile
    // A phone held sideways: the navigation moves to a rail on the left, the room above is precious.
    readonly property bool landscape: compact && width > height
    // what the system covers of the window (status bar, cut-out, gesture bar); nothing on the desktop
    // (Qt's ApplicationWindow may already keep its content clear of them, by moving the content item in: what
    // is left to do for the pages is only what that did not cover. The drawer sits over the whole window.)
    readonly property real rawSafeTop: compact ? platform.safeTop : 0
    readonly property real rawSafeBottom: compact ? platform.safeBottom : 0
    readonly property real rawSafeLeft: compact ? platform.safeLeft : 0
    readonly property real rawSafeRight: compact ? platform.safeRight : 0
    readonly property real padTop: contentItem.y
    readonly property real padLeft: contentItem.x
    readonly property real padBottom: Math.max(0, height - contentItem.y - contentItem.height)
    readonly property real padRight: Math.max(0, width - contentItem.x - contentItem.width)
    readonly property real safeTop: Math.max(0, rawSafeTop - padTop)
    readonly property real safeBottom: Math.max(0, rawSafeBottom - padBottom)
    readonly property real safeLeft: Math.max(0, rawSafeLeft - padLeft)
    readonly property real safeRight: Math.max(0, rawSafeRight - padRight)
    property bool searchOpen: false     // phone: the filter field replaces the title
    // phone: the song list whose songs are being selected (long press), null when nothing is
    property var selectionList: null
    readonly property bool selecting: selectionList !== null
    function endSelection() {
        const l = selectionList
        selectionList = null
        if (l) l.clearSelection()
    }
    // the phone's sidebar is (coming) over the page: what is behind it must not react to a finger
    readonly property bool sidebarOpen: drawer.item !== null && drawer.item.visible
    function notify(text) { toast.show(text, "", null, 2000) }   // a quick confirmation
    onSectionChanged: endSelection()
    onStackChanged: endSelection()
    function goBackOnePhoneStep() {
        // what the system's Back button does; false when there is nothing left to go back to
        if (selecting) endSelection()
        else if (drawer.item && drawer.item.opened) drawer.item.close()
        else if (fullOpen) fullOpen = false
        else if (searchOpen) { search.text = ""; searchOpen = false }
        else if (inDetail) back()
        else if (section === "match") goTo("health")
        else if (section === "compare") goTo("settings")
        else if (section === "device") goTo(deviceFrom)
        else if (section !== "home") goTo("home")
        else return false
        return true
    }
    // (for tuning the gaps to the system bars: what the window says about them, in logcat)
    Connections {
        target: platform
        function onSafeAreaChanged() {
            console.warn("Kaiku safe area: top " + platform.safeTop + " bottom " + platform.safeBottom + " left "
                         + platform.safeLeft + " right " + platform.safeRight + " (window " + win.width + "x" + win.height
                         + ", content item at " + win.contentItem.x + "," + win.contentItem.y + " size "
                         + win.contentItem.width + "x" + win.contentItem.height + ", left for the pages: top " + win.safeTop
                         + " bottom " + win.safeBottom + ")")
        }
    }
    // The system's Back (button, gesture): one step back; at the first page the app is put away
    // a popup (a menu sheet, a dialog) is open: the topmost one is what Back closes
    function popupOpen() {
        const kids = Overlay.overlay ? Overlay.overlay.children : []
        for (let i = 0; i < kids.length; ++i)
            if (kids[i].visible)
                return true
        return false
    }
    function systemBack() {
        if (popupOpen()) {
            platform.sendEscape()
            return
        }
        const stepped = goBackOnePhoneStep()
        console.warn("Kaiku back: section=" + section + " stepped=" + stepped)
        if (!stepped && platform.backMinimizes())
            platform.moveToBack()
    }
    // Qt Android delivers Back as a key; this takes it before it can close the window
    Shortcut {
        sequence: "Back"
        context: Qt.ApplicationShortcut
        enabled: win.compact
        onActivated: win.systemBack()
    }
    onClosing: (close) => {
        console.warn("Kaiku back: closing requested, compact=" + compact + " section=" + section)
        if (compact && goBackOnePhoneStep()) {
            close.accepted = false
            return
        }
        if (compact && platform.backMinimizes()) {
            // Back at the first page: put the app away and let the music go on (swipe it out of the recent apps
            // to quit)
            close.accepted = false
            platform.moveToBack()
            return
        }
        if (trayUp && (typeof appSettings === "undefined" || appSettings.closeToTray)) {
            close.accepted = false
            win.hide()
        }
    }

    // A window that is built when it is first needed, not at every start: lazy.get().open()
    component Lazy: Loader {
        active: false
        function get() {
            active = true
            return item
        }
    }
    // The same for a page: when it is first shown. It stays from then on, with its scroll position.
    component LazyPage: Loader {
        readonly property bool shown: StackLayout.isCurrentItem
        active: false
        onShownChanged: if (shown) active = true
        Component.onCompleted: if (shown) active = true
    }

    readonly property bool noFolders: library.folders.length === 0

    // --- navigation ------------------------------------------------------------
    // `section` is the top-level page; `stack` holds the album / artist / playlist
    // pages opened on top of it ({type, key}), so Back can retrace them.
    property string section: "home"
    // One panel on the right at a time: opening one closes the other.
    property bool queueOpen: false
    property bool lyricsOpen: false
    // the full-screen player; it also puts the window in full screen (off in tests)
    property bool fullOpen: false
    // The full-screen player is fully opaque: what is behind it is not drawn at all (it would
    // otherwise be walked and painted again on every frame the visualizer asks for).
    readonly property bool fullCovers: fullOpen && fullPlayer.opacity > 0.999
    property bool fullscreenWindow: !compact   // a phone shows the player in the window as it is
    property int visibilityBefore: Window.Windowed
    onFullOpenChanged: {
        spectrum.active = fullOpen
        if (!fullOpen)
            Qt.callLater(focusPage) // the page was disabled behind the view and lost the keyboard
        if (!fullscreenWindow)
            return
        if (fullOpen) {
            visibilityBefore = visibility
            visibility = Window.FullScreen
        } else {
            visibility = visibilityBefore === Window.FullScreen ? Window.Windowed : visibilityBefore
        }
    }
    // the mini player: a small window of its own; the big one is out of the way while it is up
    property bool miniOpen: false
    property bool miniHidesMain: true   // off in tests, which need the big window
    function toggleMini() { miniOpen = !miniOpen }
    onMiniOpenChanged: {
        if (miniOpen) {
            fullOpen = false
            mini.get().show()
            if (miniHidesMain)
                win.hide()
        } else {
            if (miniHidesMain) {
                win.show()
                win.raise()
                win.requestActivate()
            }
            if (mini.item) mini.item.hide() // after the big window is back, so the app never has no window
        }
    }
    onQueueOpenChanged: if (queueOpen) lyricsOpen = false
    onLyricsOpenChanged: if (lyricsOpen) queueOpen = false
    property var stack: []
    readonly property var route: stack.length > 0 ? stack[stack.length - 1] : ({type: "", key: ""})
    readonly property bool inDetail: stack.length > 0
    readonly property real barSpace: 12   // gap under the last row; the bar is docked, nothing scrolls behind it
    readonly property var trackMenu: trackMenuItem
    readonly property var dialog: appDialog
    readonly property var picker: playlistPicker
    readonly property var dnd: dragLayer
    function editTags(ids) { tagEditor.get().edit(ids) }
    function bulkTags(ids) { bulkTagsPopup.get().openFor(ids) }
    function matchTags(ids) { matchPopup.get().openFor(ids, "") }
    function compareWith(ids, releaseId) { matchPopup.get().openFor(ids, releaseId) } // straight to that release ("" = search)
    function artistPicture(name, item) { artistPicturePopup.get().openFor(name, item) }
    function shareYear(info, title) { sharePopup.get().openYear(info, title) }
    function shareLyrics() { sharePopup.get().openLyrics() }
    function sendMusic(ids, title) { sendPopup.get().openFor(ids, title) } // to a paired device
    function compareLibraries(deviceId) { goTo("compare"); libraryCompare.open(deviceId) } // what each lacks of the other
    // what a paired device plays, with its controls ("" = the last one used, or one in reach)
    property string deviceFrom: "home" // (Back goes there)
    function openDevice(deviceId) {
        fullOpen = false
        if (section !== "device") deviceFrom = section
        goTo("device")
        deviceRemote.open(deviceId)
    }
    function chooseMusicToSend(deviceId) { sendPopup.get().openChooser(deviceId) }
    function renameFiles(ids) { renamePopup.get().openFor(ids) }
    function convertSongs(ids, title) { convertPopup.get().openFor(ids, title) } // into smaller files
    function openEqualizer() { equalizerPopup.get().openIt() }
    function openOutputs(button) { outputPopup.get().openAt(button) } // where the sound goes
    function openSpeed() { speedPopup.get().openIt() }
    function measureLoudness(ids) { gainScanner.start(ids, false); goTo("settings") }
    function openSearch() { globalSearch.get().openIt() }
    function cleanDuplicates() { duplicatesPopup.get().openIt() }
    function saveLyrics() {
        const what = lyrics.saveFormat === "lyricsfile" ? qsTr("Lyrics saved next to the song (Lyricsfile)") : qsTr("Lyrics saved next to the song (.lrc)")
        const why = lyrics.saveToFile()
        if (why.length > 0) toast.showError(why, "", null)
        else notify(what)
    }
    function editLyrics() { lyricsEditor.get().openIt() }
    function editRoman(line) { romanEditor.get().openFor(line) } // fix how a line is spelled in Latin letters
    // the song's own lyrics -> LRCLIB (asks first: it is public and cannot be taken back from here)
    function publishLyrics() {
        const p = lyrics.publishPreview()
        appDialog.confirm(qsTr("Submit these lyrics to LRCLIB?"),
                          qsTr("\"%1\" by %2 (album: %3, %4 s), %5 lyrics of %6 lines, will be uploaded to lrclib.net, where anyone can use them. Only submit lyrics that are right for this exact recording. Kaiku cannot edit or remove an upload afterwards.")
                              .arg(p.title).arg(p.artist).arg(p.album.length > 0 ? p.album : qsTr("none")).arg(p.seconds)
                              .arg(p.kind === "words" ? qsTr("word-synced") : p.kind === "synced" ? qsTr("synced") : qsTr("plain")).arg(p.lines),
                          qsTr("Submit"), false, () => lyrics.publish())
    }
    readonly property bool searchable: inDetail ? route.type !== "playlist" && route.type !== "top" : ["songs", "albums", "artists", "favorites"].includes(section)
    readonly property var searchTarget: inDetail ? library.detail
                                      : section === "songs" ? library.tracks
                                      : section === "albums" ? library.albums
                                      : section === "artists" ? library.artists
                                      : section === "favorites" ? library.favorites : null
    readonly property var sectionTitles: ({home: qsTr("Home"), songs: qsTr("Library"), albums: qsTr("Albums"), artists: qsTr("Artists"),
                                           playlists: qsTr("Playlists"), favorites: qsTr("Favorites"), stats: qsTr("Stats"), year: qsTr("Year in review"), downloads: qsTr("Downloads"), settings: qsTr("Settings"), health: qsTr("Library health"), match: qsTr("Match on MusicBrainz"), compare: qsTr("Compare libraries"), device: qsTr("Other devices"), shortcuts: qsTr("Keyboard shortcuts")})

    function resetSearch() {
        searchOpen = false
        search.text = ""
        library.tracks.filter = ""
        library.albums.filter = ""
        library.artists.filter = ""
        library.favorites.filter = ""
        library.detail.filter = ""
    }
    function openRoute(r) {
        if (r.type === "album") library.openAlbum(r.key)
        else if (r.type === "artist") library.openArtist(r.key)
        else if (r.type === "playlist") library.openPlaylist(Number(r.key))
        else if (r.type === "smart") library.openSmart(r.key)
        else if (r.type === "health") library.openHealth(r.key)
        else if (r.type === "format") library.openFormat(r.key)
    }
    function push(type, key) {
        if (!key && key !== 0)
            return
        if (route.type === type && route.key === key)
            return // already there
        fullOpen = false // anything opened from the full-screen player (its queue's menu) is shown in the window
        resetSearch()
        stack = stack.concat([{type: type, key: key}])
        openRoute(route)
    }
    function showAlbum(key) { push("album", key) }
    function showArtist(key) { push("artist", key) }
    function showPlaylist(id) { push("playlist", id) }
    function showSmart(id) { push("smart", id) }
    function showHealth(key) { push("health", key) }
    function showFormat(key) { push("format", key) }
    function back() {
        if (!inDetail)
            return
        resetSearch()
        stack = stack.slice(0, -1)
        if (inDetail)
            openRoute(route)
        else
            library.closeDetail()
    }
    function goTo(name) {
        resetSearch()
        stack = []
        library.closeDetail()
        section = name
    }
    function chooseFolder() { folderDialog.open() }

    // Play a whole album / artist / playlist from a card, without opening it.
    // (Only called from top-level pages, where no detail page is showing.)
    function playAlbum(key) { library.openAlbum(key); player.playModel(library.detail, 0); library.closeDetail() }
    function playArtist(key) { library.openArtist(key); player.playModel(library.detail, 0); library.closeDetail() }
    function playSmart(id) { library.openSmart(id); player.playModel(library.detail, 0); library.closeDetail() }
    function playPlaylist(id) { library.openPlaylist(id); player.playModel(library.detail, 0); library.closeDetail() }

    function newPlaylist() {
        appDialog.ask(qsTr("New playlist"), "", qsTr("Playlist name"), qsTr("Create"), name => {
            const id = library.createPlaylist(name)
            if (id > 0)
                showPlaylist(id)
        })
    }
    function newSmart() { smartEditor.get().openNew() }
    function editSmart(id) { smartEditor.get().openFor(id) }
    function deleteSmart(id, name) {
        appDialog.confirm(qsTr("Delete “%1”?").arg(name), qsTr("The songs stay in your library."),
                          qsTr("Delete"), true, () => library.deleteSmartPlaylist(id))
    }
    function renamePlaylist(id, current) {
        appDialog.ask(qsTr("Rename playlist"), current, qsTr("Playlist name"), qsTr("Rename"),
                      name => library.renamePlaylist(id, name))
    }
    // "No local lyrics" -> look the songs up on LRCLIB and save what is found next to them
    function fetchLyrics(count) {
        appDialog.confirm(qsTr("Fetch lyrics for %1 songs?").arg(count),
                          qsTr("Each song's title, first artist, album and length are sent to lrclib.net, one song at a time. What is found is saved next to the song as a .lrc file (or a Lyricsfile when it has word timings). Songs that already have lyrics of their own are left alone."),
                          qsTr("Fetch"), false, () => lyricsFetcher.start(library.healthTrackIds("no-lyrics")))
    }

    // ---- playlists as files, and the backup of your data ---------------------------------------
    function importPlaylist() { m3uOpenDialog.open() }
    function exportPlaylist(id, name) {
        exportingId = id
        m3uSaveDialog.currentFile = library.suggestedFile("music", name.replace(/[\\/:*?"<>|]/g, "_") + ".m3u8")
        m3uSaveDialog.open()
    }
    property real exportingId: 0
    function importPlaylistFile(path) {
        const r = library.importPlaylist(path)
        if (!r.ok) {
            appDialog.info(qsTr("Could not import"), r.error + (r.missing && r.missing.length ? "\n\n" + r.missing.slice(0, 8).join("\n") : ""))
            return
        }
        showPlaylist(r.playlistId)
        if (r.missing.length > 0)
            appDialog.info(qsTr("Imported “%1”").arg(r.name),
                           qsTr("%1 songs added. %2 were not found in your library:").arg(r.added).arg(r.missing.length)
                           + "\n\n" + r.missing.slice(0, 8).join("\n") + (r.missing.length > 8 ? "\n…" : ""))
        else
            toast.show(qsTr("Imported “%1” with %2 songs").arg(r.name).arg(r.added), "", null)
    }
    function exportPlaylistFile(id, path) {
        const r = library.exportPlaylist(id, path, false)
        if (r.ok)
            toast.show(qsTr("Saved “%1” with %2 songs").arg(r.name).arg(r.count), "", null)
        else
            appDialog.info(qsTr("Could not export"), r.error)
    }
    function backupData() {
        backupSaveDialog.currentFile = library.suggestedFile("documents", "kaiku-backup-" + Qt.formatDate(new Date(), "yyyy-MM-dd") + ".json")
        backupSaveDialog.open()
    }
    function backupFile(path) {
        const r = library.backupWrite(path)
        if (r.ok)
            toast.show(qsTr("Backup saved: %1 playlists, %2 hearts, %3 plays").arg(r.playlists).arg(r.favorites).arg(r.plays), "", null)
        else
            appDialog.info(qsTr("Could not back up"), r.error)
    }
    function restoreData() { backupOpenDialog.open() }
    function restoreFile(path) {
        const r = library.backupInspect(path)
        if (!r.ok) {
            appDialog.info(qsTr("Could not restore"), r.error)
            return
        }
        const parts = []
        if (r.playlists > 0) parts.push(qsTr("%1 playlists").arg(r.playlists))
        if (r.favorites > 0) parts.push(qsTr("%1 hearts").arg(r.favorites))
        if (r.instrumental > 0) parts.push(qsTr("%1 instrumental marks").arg(r.instrumental))
        if (r.plays > 0) parts.push(qsTr("%1 plays").arg(r.plays))
        if (r.smart > 0) parts.push(qsTr("%1 smart playlists").arg(r.smart))
        let note = r.unmatched > 0 ? "\n\n" + qsTr("%1 songs in the file are not in your library and are skipped.").arg(r.unmatched) : ""
        if (parts.length === 0) {
            appDialog.info(qsTr("Nothing to restore"), qsTr("Everything in that backup is already here.") + note)
            return
        }
        appDialog.confirm(qsTr("Restore this backup?"),
                          qsTr("This adds %1. Nothing you have now is removed or changed.").arg(parts.join(", ")) + note,
                          qsTr("Restore"), false, () => {
                              const d = library.backupRestore(path)
                              toast.show(d.ok ? qsTr("Backup restored") : d.error, "", null)
                          })
    }
    // "No cover" -> find the albums' front covers (MusicBrainz + Cover Art Archive) and put them into the songs
    function fetchCovers(count) {
        appDialog.confirm(qsTr("Look for covers for %1 songs?").arg(count),
                          qsTr("Each album's title and artist are sent to musicbrainz.org, one album at a time, and the picture is downloaded from coverartarchive.org. A cover that is found is written into the files of that album's songs that have none. Songs that already have a cover are left alone."),
                          qsTr("Look for covers"), false, () => coverFetcher.start(library.healthTrackIds("no-cover")))
    }
    function deletePlaylist(id, name) {
        appDialog.confirm(qsTr("Delete “%1”?").arg(name), qsTr("The songs stay in your library."),
                          qsTr("Delete"), true, () => library.deletePlaylist(id))
    }

    Connections {
        target: library
        // the open playlist was deleted
        function onDetailGone() {
            win.stack = win.stack.slice(0, -1)
            if (win.inDetail)
                win.openRoute(win.route)
        }
    }

    FilePicker {
        id: folderDialog
        kind: "folder"
        title: qsTr("Add a music folder")
        onAccepted: library.addFolder(selected)
    }

    FilePicker {
        id: m3uOpenDialog
        title: qsTr("Import a playlist")
        nameFilters: [qsTr("Playlists (*.m3u *.m3u8)"), qsTr("All files (*)")]
        onAccepted: win.importPlaylistFile(selected.toString())
    }
    FilePicker {
        id: m3uSaveDialog
        kind: "save"
        title: qsTr("Export playlist")
        defaultSuffix: "m3u8"
        nameFilters: [qsTr("Playlists (*.m3u8)")]
        onAccepted: win.exportPlaylistFile(win.exportingId, selected.toString())
    }
    FilePicker {
        id: artistPictureDialog
        property string artist
        title: qsTr("Choose a picture of %1").arg(artist)
        nameFilters: [qsTr("Images (*.jpg *.jpeg *.png *.webp *.bmp)")]
        onAccepted: {
            const why = artistPictures.choose(artist, selected.toString())
            if (why.length > 0) toast.showError(why, "", null)
        }
    }
    Connections {
        target: artistPictures
        function onLooked(artist, found, message) { if (!found) toast.show(message, "", null) }
    }
    FilePicker {
        id: backupSaveDialog
        kind: "save"
        title: qsTr("Back up your data")
        defaultSuffix: "json"
        nameFilters: [qsTr("Kaiku backup (*.json)")]
        onAccepted: win.backupFile(selected.toString())
    }
    FilePicker {
        id: backupOpenDialog
        title: qsTr("Restore a backup")
        nameFilters: [qsTr("Kaiku backup (*.json)"), qsTr("All files (*)")]
        onAccepted: win.restoreFile(selected.toString())
    }

    AppDialog {
        id: appDialog
        objectName: "appDialog"
    }
    TrackMenu {
        id: trackMenuItem
        app: win
    }
    PlaylistPicker {
        id: playlistPicker
        app: win
    }
    Lazy {
        id: smartEditor
        sourceComponent: SmartEditor {
            objectName: "smartEditor"
            app: win
        }
    }
    Lazy {
        id: downloadOptions
        sourceComponent: DownloadOptions {
            objectName: "downloadOptions"
        }
    }
    Lazy {
        id: tagEditor
        sourceComponent: TagEditor {
            app: win
        }
    }
    Lazy {
        id: bulkTagsPopup
        sourceComponent: BulkTagsPopup {
            objectName: "bulkTagsPopup"
            app: win
        }
    }
    Lazy {
        id: artistPicturePopup
        sourceComponent: ArtistPicturePopup {
            objectName: "artistPicturePopup"
            app: win
            onChooseRequested: (name) => {
                artistPictureDialog.artist = name
                artistPictureDialog.open()
            }
        }
    }
    Lazy {
        id: sharePopup
        sourceComponent: SharePopup {
            objectName: "sharePopup"
            app: win
        }
    }
    Lazy {
        id: sendPopup
        sourceComponent: SendPopup {
            objectName: "sendPopup"
            app: win
        }
    }
    Lazy {
        id: matchPopup
        sourceComponent: MatchPopup {
            objectName: "matchPopup"
            app: win
        }
    }
    Lazy {
        id: convertPopup
        sourceComponent: ConvertPopup {
            objectName: "convertPopup"
            app: win
        }
    }
    Lazy {
        id: renamePopup
        sourceComponent: RenamePopup {
            objectName: "renamePopup"
            app: win
        }
    }
    Lazy {
        id: mini
        sourceComponent: MiniPlayer {
            objectName: "miniPlayer"
            visible: false
            onExpandRequested: win.miniOpen = false
        }
    }
    Lazy {
        id: speedPopup
        sourceComponent: SpeedPopup {
            objectName: "speedPopup"
        }
    }
    Lazy {
        id: outputPopup
        sourceComponent: OutputPopup {
            objectName: "outputPopup"
        }
    }
    Lazy {
        id: equalizerPopup
        sourceComponent: EqualizerPopup {
            objectName: "equalizerPopup"
        }
    }
    Lazy {
        id: romanEditor
        sourceComponent: RomanEditor {
            objectName: "romanEditor"
            app: win
        }
    }
    Lazy {
        id: lyricsEditor
        sourceComponent: LyricsEditor {
            objectName: "lyricsEditor"
            app: win
        }
    }
    Lazy {
        id: duplicatesPopup
        sourceComponent: DuplicatesPopup {
            objectName: "duplicatesPopup"
            app: win
        }
    }
    Lazy {
        id: globalSearch
        sourceComponent: GlobalSearch {
            objectName: "globalSearch"
            app: win
        }
    }

    // The accent colours follow the playing cover (Settings > Appearance); the surfaces stay Tokyo Night.
    Binding { target: Theme; property: "coverOn"; value: appSettings.coverTheme }
    Binding { target: Theme; property: "coverPrimary"; value: coverTheme.primary }
    Binding { target: Theme; property: "coverContainer"; value: coverTheme.container }
    Binding { target: Theme; property: "coverTertiary"; value: coverTheme.tertiary }

    // The phone's sidebar: slides in from the left edge (swipe, or the menu button).
    Loader {
        id: drawer
        active: win.compact
        sourceComponent: Drawer {
            id: drawerItem
            objectName: "drawer"
            edge: Qt.LeftEdge
            width: Math.min(300, win.width * 0.84)
            height: win.height
            padding: 0
            topPadding: win.rawSafeTop
            bottomPadding: win.rawSafeBottom
            leftPadding: win.rawSafeLeft
            modal: true
            interactive: win.compact && !win.fullOpen
            dragMargin: 0   // no swipe from the edge (the system uses it for Back); the menu button opens it
            background: null
            Sidebar {
                anchors.fill: parent
                radius: 0
                namePrefix: "drawer_"
                collapsible: false
                section: win.inDetail ? "" : win.section
                onNavigate: (name) => { drawerItem.close(); win.goTo(name) }
            }
        }
    }

    Sidebar {
        id: sidebar
        objectName: "sidebar"
        visible: !win.compact && !win.fullCovers
        enabled: !win.fullOpen // nothing behind the full-screen player reacts, to the mouse or the keyboard
        anchors {
            left: parent.left
            top: parent.top
            bottom: playerBar.top
            margins: 12
        }
        collapsible: !win.compact
        collapsed: !win.compact && appSettings.sidebarCollapsed
        width: win.compact ? 0 : collapsed ? 76 : 268
        Behavior on width { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
        section: win.inDetail ? "" : win.section
        onNavigate: (name) => win.goTo(name)
        onToggleCollapsed: appSettings.sidebarCollapsed = !appSettings.sidebarCollapsed
    }

    Item {
        id: content
        visible: !win.fullCovers
        enabled: !win.fullOpen
        anchors {
            left: win.landscape ? bottomNav.right : win.compact ? parent.left : sidebar.right
            right: lyricsPanel.visible ? lyricsPanel.left : queuePanel.visible ? queuePanel.left : parent.right
            top: parent.top
            bottom: playerBar.top
            leftMargin: 12 + (win.compact && !win.landscape ? win.safeLeft : 0)
            rightMargin: 12 + win.safeRight
            topMargin: (win.compact ? 0 : 12) + win.safeTop
        }

        // --- header: title + search ----------------------------------------
        RowLayout {
            id: header
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
            }
            height: win.compact ? 48 : 56
            spacing: win.compact ? 8 : 16

            IconButton {
                objectName: "menuButton"
                visible: win.compact && !win.inDetail && !win.searchOpen
                icon: "menu"
                iconColor: Theme.text
                onClicked: drawer.item.open()
            }
            IconButton {
                objectName: "backButton"
                visible: win.inDetail
                implicitWidth: 48
                implicitHeight: 48
                icon: "arrowBack"
                iconColor: Theme.text
                onClicked: win.back()
            }
            Label {
                visible: !win.inDetail && !(win.compact && win.searchOpen)
                Layout.leftMargin: win.compact ? 0 : 12
                Layout.fillWidth: win.compact
                elide: Text.ElideRight
                text: win.sectionTitles[win.section]
                color: Theme.text
                font.pixelSize: win.compact ? 22 : 28
                font.weight: Font.Medium
            }
            Label {
                Layout.alignment: Qt.AlignBottom
                Layout.bottomMargin: 8
                visible: !win.compact && !win.inDetail && win.searchTarget !== null && win.searchTarget.totalCount > 0
                text: win.searchTarget === null ? "" : win.searchTarget.filter.length > 0
                      ? qsTr("%1 of %2").arg(win.searchTarget.count).arg(win.searchTarget.kindCount ?? win.searchTarget.totalCount)
                      : (win.searchTarget.kindCount ?? win.searchTarget.totalCount)
                color: Theme.textMuted
                font.pixelSize: 14
            }

            Item {
                Layout.fillWidth: true
                visible: !win.compact || win.inDetail
            }

            PillButton {
                id: downloadOptionsButton
                objectName: "downloadOptionsButton"
                visible: win.section === "downloads" && !win.inDetail
                icon: "tune"
                text: win.compact ? "" : qsTr("Options")
                filled: false
                onClicked: downloadOptions.get().openAt(downloadOptionsButton)
            }

            PillButton {
                objectName: "newSmartButton"
                visible: win.section === "playlists" && !win.inDetail
                icon: "tune"
                text: win.compact ? "" : qsTr("New smart playlist")
                filled: false
                onClicked: win.newSmart()
            }

            PillButton {
                objectName: "newPlaylistButton"
                visible: win.section === "playlists" && !win.inDetail
                icon: "add"
                text: win.compact ? "" : qsTr("New playlist")
                onClicked: win.newPlaylist()
            }

            Rectangle {
                visible: win.searchable && (!win.compact || win.searchOpen)
                // 340 when there is room; shrinks when a side panel takes space
                Layout.preferredWidth: Math.max(160, Math.min(340, header.width - 330))
                Layout.fillWidth: win.compact
                Layout.fillHeight: true
                radius: height / 2
                color: Theme.card
                border.color: search.activeFocus ? Theme.primary : "transparent"
                border.width: 2

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 8
                    spacing: 10

                    Icon {
                        name: "search"
                        color: Theme.textMuted
                        size: 22
                    }
                    TextField {
                        id: search
                        objectName: "searchField"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        placeholderText: win.inDetail ? qsTr("Search this page")
                                       : win.section === "albums" ? qsTr("Search albums")
                                       : win.section === "artists" ? qsTr("Search artists")
                                       : win.section === "favorites" ? qsTr("Search favorites")
                                       : qsTr("Search songs, artists, albums")
                        placeholderTextColor: Theme.textMuted
                        color: Theme.text
                        font.pixelSize: 15
                        verticalAlignment: TextInput.AlignVCenter
                        selectByMouse: true
                        background: null
                        onTextChanged: if (win.searchTarget)
                            win.searchTarget.filter = text
                        Keys.onEscapePressed: {
                            text = ""
                            win.focusPage()
                        }
                        // the phone's keyboard says "Done": it only puts the keyboard away
                        EnterKey.type: Qt.EnterKeyDone
                        function enter() {
                            if (win.compact) {
                                win.dropSearchFocus()
                            } else if (win.section === "songs" && !win.inDetail && songsPage.list.count > 0) {
                                player.playModel(library.tracks, 0)
                                win.focusPage()
                            }
                        }
                        Keys.onReturnPressed: enter()
                        Keys.onEnterPressed: enter()
                    }
                    IconButton {
                        implicitWidth: 36
                        implicitHeight: 36
                        icon: "close"
                        iconSize: 18
                        visible: search.text.length > 0 || win.compact
                        onClicked: {
                            search.text = ""
                            if (win.compact)
                                win.searchOpen = false
                        }
                    }
                }
            }
            IconButton { // (the computer has it in the player bar, which a phone only shows while there is a song)
                objectName: "headerDevices"
                visible: win.compact && win.section === "home" && !win.inDetail && deviceSync.hasPaired
                icon: "devices"
                onClicked: win.openDevice("")
            }
            IconButton {
                objectName: "globalSearchButton"
                visible: !(win.compact && win.searchOpen)
                icon: "search"
                // a phone has one search button: it filters the page when the page can be filtered
                onClicked: {
                    if (win.compact && win.searchable) {
                        win.searchOpen = true
                        search.forceActiveFocus()
                    } else {
                        win.openSearch()
                    }
                }
            }
        }

        // --- pages -----------------------------------------------------------
        // Pages stay alive once they are built, so each keeps its scroll position.
        StackLayout {
            id: pages
            anchors {
                left: parent.left
                right: parent.right
                top: header.bottom
                topMargin: 12
                bottom: parent.bottom
            }
            currentIndex: win.inDetail ? (win.route.type === "top" ? 7 : 4) : win.section === "favorites" ? 5 : win.section === "stats" ? 6 : win.section === "year" ? 13 : win.section === "home" ? 8 : win.section === "downloads" ? 9 : win.section === "settings" ? 10 : win.section === "health" ? 11 : win.section === "shortcuts" ? 12 : win.section === "match" ? 14 : win.section === "compare" ? 15 : win.section === "device" ? 16 : ["songs", "albums", "artists", "playlists"].indexOf(win.section)

            SongsPage {
                id: songsPage
                app: win
            }
            AlbumsPage {
                app: win
            }
            ArtistsPage {
                app: win
            }
            PlaylistsPage {
                app: win
            }
            DetailPage {
                id: detailPage
                app: win
                // the "View All" lists are pages of their own
                route: win.route.type === "top" ? ({type: "", key: ""}) : win.route
            }
            FavoritesPage {
                id: favoritesPage
                app: win
            }
            LazyPage {
                sourceComponent: StatsPage {
                    objectName: "statsPage"
                    app: win
                }
            }
            LazyPage {
                sourceComponent: TopListPage {
                    objectName: "topListPage"
                    app: win
                    kind: win.route.type === "top" ? String(win.route.key) : "songs"
                }
            }
            HomePage {
                id: homePage
                objectName: "homePage"
                app: win
            }
            LazyPage {
                sourceComponent: DownloadsPage {
                    objectName: "downloadsPage"
                    app: win
                }
            }
            LazyPage {
                sourceComponent: SettingsPage {
                    objectName: "settingsPage"
                    app: win
                }
            }
            LazyPage {
                sourceComponent: HealthPage {
                    objectName: "healthPage"
                    app: win
                }
            }
            LazyPage {
                sourceComponent: ShortcutsPage {
                    objectName: "shortcutsPage"
                    app: win
                }
            }
            LazyPage {
                sourceComponent: YearPage {
                    objectName: "yearPage"
                    app: win
                }
            }
            LazyPage {
                sourceComponent: MatchPage {
                    objectName: "matchPage"
                    app: win
                }
            }
            LazyPage {
                sourceComponent: ComparePage {
                    objectName: "comparePage"
                    app: win
                }
            }
            LazyPage {
                sourceComponent: DevicePage {
                    objectName: "devicePage"
                    app: win
                }
            }
        }
    }

    // Puts the on-screen keyboard away and takes the focus off the search box.
    function dropSearchFocus() {
        if (!search.activeFocus) return
        search.focus = false
        win.contentItem.forceActiveFocus()
        Qt.inputMethod.hide()
    }

    // A touch anywhere but the search box puts the keyboard away. Platform watches every press in the window
    // (nothing is taken from what was touched), which works whatever the touched item does with the touch.
    Connections {
        target: platform
        enabled: win.compact && search.activeFocus
        function onPressedAt(x, y) {
            const p = search.mapFromItem(null, x, y)
            if (!search.contains(p))
                win.dropSearchFocus()
        }
    }

    function focusPage() {
        if (inDetail) detailPage.list.forceActiveFocus()
        else if (section === "songs") songsPage.list.forceActiveFocus()
        else if (section === "favorites") favoritesPage.list.forceActiveFocus()
    }

    // The queue panel sits right of the pages, above the player bar. It slides
    // open by growing its width; the pages shrink to make room.
    QueuePanel {
        id: queuePanel
        enabled: !win.fullOpen // nothing behind the full-screen player reacts, to the mouse or the keyboard
        objectName: "queuePanel"
        app: win
        visible: width > 1
        width: win.queueOpen && !win.compact ? 380 : 0
        anchors {
            right: parent.right
            rightMargin: 12
            top: parent.top
            topMargin: 12
            bottom: playerBar.top
            bottomMargin: 12
        }
        Behavior on width {
            NumberAnimation { duration: 180; easing.type: Easing.OutCubic }
        }
        onCloseRequested: win.queueOpen = false
    }

    LyricsPanel {
        id: lyricsPanel
        onPictureRequested: win.shareLyrics()
        onEditRequested: win.editLyrics()
        onPublishRequested: win.publishLyrics()
        onRomanRequested: line => win.editRoman(line)
        enabled: !win.fullOpen // nothing behind the full-screen player reacts, to the mouse or the keyboard
        objectName: "lyricsPanel"
        visible: width > 1
        width: win.lyricsOpen && !win.compact ? 420 : 0
        anchors {
            right: parent.right
            rightMargin: 12
            top: parent.top
            topMargin: 12
            bottom: playerBar.top
            bottomMargin: 12
        }
        Behavior on width {
            NumberAnimation { duration: 180; easing.type: Easing.OutCubic }
        }
        onCloseRequested: win.lyricsOpen = false
    }

    BottomNav {
        id: bottomNav
        objectName: "bottomNav"
        visible: win.compact && !win.fullCovers
        enabled: !win.fullOpen
        vertical: win.landscape
        insetTop: win.safeTop
        insetBottom: win.safeBottom
        insetLeft: win.safeLeft
        // along the bottom edge, or (landscape) a rail down the left edge
        width: win.landscape ? implicitWidth : win.width
        height: !win.compact ? 0 : win.landscape ? win.height : implicitHeight
        section: win.inDetail ? "songs" : win.section
        onNavigate: (name) => win.goTo(name)
        anchors {
            left: parent.left
            bottom: parent.bottom
        }
    }

    // the navigation's colour on down under the gesture bar, when the content item stops above it
    Rectangle {
        visible: win.compact && !win.landscape && bottomNav.visible && win.padBottom > 0
        color: Theme.surface
        x: 0
        y: win.contentItem.height
        width: win.contentItem.width
        height: win.padBottom
    }

    PlayerBar {
        id: playerBar
        compact: win.compact
        visible: !win.fullCovers && height > 0
        enabled: !win.fullOpen // nothing behind the full-screen player reacts, to the mouse or the keyboard
        objectName: "playerBar"
        queueOpen: win.queueOpen
        dnd: dragLayer
        lyricsOpen: win.lyricsOpen
        onQueueClicked: win.queueOpen = !win.queueOpen
        onLyricsClicked: win.lyricsOpen = !win.lyricsOpen
        onOutputClicked: button => win.openOutputs(button)
        onMiniClicked: win.toggleMini()
        onSpeedClicked: win.openSpeed()
        onDevicesClicked: win.openDevice("")
        onArtistClicked: (name) => win.showArtist(name)
        onFullClicked: win.fullOpen = true
        // docked: full width along the bottom edge (a phone: just above the bottom navigation)
        anchors {
            left: win.landscape ? bottomNav.right : parent.left
            right: parent.right
            bottom: win.compact && !win.landscape ? bottomNav.top : parent.bottom
            rightMargin: win.safeRight
            bottomMargin: win.landscape ? win.safeBottom : 0
        }
    }

    FullPlayer {
        id: fullPlayer
        objectName: "fullPlayer"
        app: win
        anchors.fill: parent
        open: win.fullOpen
        onCloseRequested: win.fullOpen = false
        onArtistClicked: (name) => { win.fullOpen = false; win.showArtist(name) }
        onAlbumClicked: { win.fullOpen = false; win.showAlbum(library.albumKeyOf(player.currentId)) }
    }

    StoragePrompt {
        anchors.fill: parent
        z: 50
    }

    // only while songs are being selected (it is not built, and not asking about favorites, otherwise)
    Loader {
        id: selectionBarLoader
        z: 40
        active: win.selecting
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        sourceComponent: SelectionBar {
            objectName: "selectionBar"
            app: win
        }
    }

    Connections {
        target: updates
        function onFound(name) {
            toast.show((updates.message + " " + updates.hint).trim(), qsTr("Show"), () => Qt.openUrlExternally(updates.page), 15000)
        }
    }
    Connections {
        target: deviceSync
        function onPaired(name) { toast.show(qsTr("Paired with %1").arg(name), "", null) }
        // syncs that start by themselves are quiet; Settings shows how they went
        function onSynced(name, summary, asked) { if (asked) toast.show(qsTr("Synced with %1").arg(name) + ". " + summary, "", null) }
        function onSyncFailed(name, message, asked) { if (asked) toast.showError(message, "", null) }
        function onTransferStarted(name, sending, songs) {
            if (!sending) toast.show(songs === 1 ? qsTr("Receiving a song from %1").arg(name) : qsTr("Receiving %1 songs from %2").arg(songs).arg(name), "", null)
        }
        function onTransferFinished(name, sending, ok, message) {
            if (sendPopup.item) sendPopup.item.close() // (messages show behind an open window)
            if (ok) toast.show((sending ? qsTr("Sent to %1").arg(name) : qsTr("Received from %1").arg(name)) + ": " + message, "", null)
            else toast.showError(message, "", null)
        }
    }
    Connections {
        target: deviceRemote
        function onMoved(message) { toast.show(message, "", null) }
        function onFailed(message) { toast.showError(message, "", null) }
        function onPlayed(id, message) {
            if (win.section === "device") toast.show(message, "", null)
            else toast.show(message, qsTr("Controls"), () => win.openDevice(id))
        }
        function onNotThere(id, trackId, title) {
            const d = deviceSync.devices.find(x => x.id === id)
            toast.showError(qsTr("“%1” is not on %2").arg(title).arg(d ? d.name : ""), qsTr("Send it"), () => win.sendMusic([trackId], title))
        }
        function onArrived(from, message) { toast.show(qsTr("Music from %1").arg(from) + message, "", null) }
    }
    Connections {
        target: converter
        function onFinished(message, ok) {
            if (convertPopup.item) convertPopup.item.close()
            if (ok) toast.show(message, "", null)
            else toast.showError(message, "", null)
        }
    }
    // (the lyrics panel shows this itself; the phone has none)
    Connections {
        target: lyrics
        enabled: win.compact
        function onPublishChanged() {
            if (lyrics.publishState === "done") win.notify(lyrics.publishMessage)
            else if (lyrics.publishState === "failed") toast.showError(lyrics.publishMessage, "", null)
        }
    }
    Toast {
        id: toast
        objectName: "toast"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: playerBar.top
        anchors.bottomMargin: 16
    }
    Connections {
        target: player
        function onErrorOccurred(message) {
            toast.showError(message, player.queuePosition + 1 < player.queueLength ? qsTr("Next") : "", () => player.next())
        }
        function onQueueChanged() {
            if (player.canUndoClear)
                toast.show(qsTr("Queue cleared"), qsTr("Undo"), () => player.undoClearQueue())
            else if (toast.text === qsTr("Queue cleared"))
                toast.hide()
        }
    }

    Connections {
        target: library
        function onProblem(message) { toast.showError(message, "", null) }
    }
    Connections {
        target: downloader
        function onFailed(title, reason) {
            if (win.section !== "downloads")
                toast.showError(qsTr("Download failed: %1 — %2").arg(title).arg(reason), qsTr("Show"), () => win.goTo("downloads"))
        }
    }

    // Files and folders dragged in from the file manager: their songs go to the end of the queue (and start
    // by themselves when nothing is playing).
    DropArea {
        id: fileDrop
        objectName: "fileDrop"
        anchors.fill: parent
        enabled: !platform.isMobile
        z: 900
        onDropped: (drop) => {
            if (drop.hasUrls)
                fileOpener.addToQueue(drop.urls.map(u => u.toString()))
            drop.accepted = drop.hasUrls
        }
        Rectangle {
            objectName: "fileDropHint"
            anchors.fill: parent
            anchors.margins: 6
            visible: fileDrop.containsDrag
            radius: Theme.radiusL
            color: Theme.alpha(Theme.primary, 0.12)
            border.color: Theme.primary
            border.width: 2
            Label {
                anchors.centerIn: parent
                text: qsTr("Drop songs or folders to add them to the queue")
                color: Theme.text
                font.pixelSize: 20
                font.weight: Font.Medium
            }
        }
    }
    Connections {
        target: fileOpener
        function onOpened(count, queued) {
            if (count === 0)
                toast.show(qsTr("Kaiku can't play those: no songs found"), "", null)
            else if (queued)
                toast.show(count === 1 ? qsTr("Added 1 song to the queue") : qsTr("Added %1 songs to the queue").arg(count), "", null)
            else
                toast.show(count === 1 ? qsTr("Playing 1 song") : qsTr("Playing %1 songs").arg(count), "", null)
        }
    }

    DragLayer {
        id: dragLayer
        objectName: "dragLayer"
        anchors.fill: parent
        z: 1000
        fullOpen: win.fullOpen
    }

    // --- shortcuts -----------------------------------------------------------
    AppShortcut {
        action: "playPause"
        enabled: !search.activeFocus && !appDialog.opened
        onActivated: player.toggle()
    }
    AppShortcut {
        action: "search"
        enabled: win.searchable
        onActivated: {
            search.forceActiveFocus()
            search.selectAll()
        }
    }
    AppShortcut {
        action: "undoClear"
        enabled: player.canUndoClear
        onActivated: player.undoClearQueue()
    }
    AppShortcut {
        action: "globalSearch"
        onActivated: win.openSearch()
    }
    AppShortcut {
        action: "queue"
        onActivated: win.queueOpen = !win.queueOpen
    }
    AppShortcut {
        action: "lyrics"
        onActivated: win.lyricsOpen = !win.lyricsOpen
    }
    AppShortcut {
        action: "miniPlayer"
        onActivated: win.toggleMini()
    }
    AppShortcut {
        action: "fullscreen"
        onActivated: win.fullOpen = !win.fullOpen
    }
    Shortcut {
        sequence: "Escape"
        enabled: win.fullOpen
        onActivated: win.fullOpen = false
    }
    AppShortcut {
        action: "back"
        enabled: win.inDetail
        onActivated: win.back()
    }
    AppShortcut {
        action: "next"
        onActivated: player.next()
    }
    AppShortcut {
        action: "previous"
        onActivated: player.previous()
    }
    AppShortcut {
        action: "volumeUp"
        onActivated: player.volume = Math.min(1, player.volume + 0.05)
    }
    AppShortcut {
        action: "volumeDown"
        onActivated: player.volume = Math.max(0, player.volume - 0.05)
    }
    AppShortcut {
        action: "speedUp"
        onActivated: player.speed = Math.min(2, player.speed + 0.05)
    }
    AppShortcut {
        action: "speedDown"
        onActivated: player.speed = Math.max(0.5, player.speed - 0.05)
    }
    AppShortcut {
        action: "speedReset"
        onActivated: player.speed = 1
    }
    AppShortcut {
        action: "mute"
        onActivated: player.toggleMute()
    }
    AppShortcut {
        action: "shortcuts"
        onActivated: win.goTo("shortcuts")
    }
}

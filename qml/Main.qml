import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

ApplicationWindow {
    id: win

    width: 1180
    height: 760
    minimumWidth: compact ? 0 : 900
    minimumHeight: compact ? 0 : 520
    visible: true
    title: Player.hasCurrent ? Player.title + " — " + Player.artist : "Kaiku"
    color: Theme.bg
    // On Android the window reaches under the status bar and the navigation bar (they show the app's colour).
    // Android 15 and newer do that by themselves; this asks Qt to do it on Android 14 and older too.
    // (Qt before 6.9 has no such flag: then this is just a normal window.)
    flags: Platform.isAndroid ? (Qt.Window | (Qt.ExpandedClientAreaHint || 0)) : Qt.Window

    font.family: Theme.fontFamily
    font.pixelSize: 14

    // Set by the app when a system tray icon is up: closing then only hides the window
    // (unless the user turned that off in the settings).
    property bool trayUp: false
    // The phone-sized interface: bottom navigation, a slide-out sidebar, a compact player bar.
    readonly property bool compact: Platform.isMobile
    // A phone held sideways: the navigation moves to a rail on the left, the room above is precious.
    readonly property bool landscape: compact && width > height
    // what the system covers of the window (status bar, cut-out, gesture bar); nothing on the desktop
    // (Qt's ApplicationWindow may already keep its content clear of them, by moving the content item in: what
    // is left to do for the pages is only what that did not cover. The drawer sits over the whole window.)
    readonly property real rawSafeTop: compact ? Platform.safeTop : 0
    readonly property real rawSafeBottom: compact ? Platform.safeBottom : 0
    readonly property real rawSafeLeft: compact ? Platform.safeLeft : 0
    readonly property real rawSafeRight: compact ? Platform.safeRight : 0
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
        else if (searchOpen) { header.search.text = ""; searchOpen = false }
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
        target: Platform
        function onSafeAreaChanged() {
            console.warn("Kaiku safe area: top " + Platform.safeTop + " bottom " + Platform.safeBottom + " left "
                         + Platform.safeLeft + " right " + Platform.safeRight + " (window " + win.width + "x" + win.height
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
            Platform.sendEscape()
            return
        }
        const stepped = goBackOnePhoneStep()
        console.warn("Kaiku back: section=" + section + " stepped=" + stepped)
        if (!stepped && Platform.backMinimizes())
            Platform.moveToBack()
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
        if (compact && Platform.backMinimizes()) {
            // Back at the first page: put the app away and let the music go on (swipe it out of the recent apps
            // to quit)
            close.accepted = false
            Platform.moveToBack()
            return
        }
        if (trayUp && (AppSettings.closeToTray)) {
            close.accepted = false
            win.hide()
        }
    }

    readonly property bool noFolders: Library.folders.length === 0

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
        Spectrum.active = fullOpen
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
            popups.mini.get().show()
            if (miniHidesMain)
                win.hide()
        } else {
            if (miniHidesMain) {
                win.show()
                win.raise()
                win.requestActivate()
            }
            if (popups.mini.item) popups.mini.item.hide() // after the big window is back, so the app never has no window
        }
    }
    onQueueOpenChanged: if (queueOpen) lyricsOpen = false
    onLyricsOpenChanged: if (lyricsOpen) queueOpen = false
    property var stack: []
    readonly property var route: stack.length > 0 ? stack[stack.length - 1] : ({type: "", key: ""})
    readonly property bool inDetail: stack.length > 0
    readonly property real barSpace: 12   // gap under the last row; the bar is docked, nothing scrolls behind it
    readonly property var trackMenu: popups.trackMenu
    readonly property var dialog: popups.dialog
    readonly property var picker: popups.picker
    readonly property var dnd: dragLayer
    function editTags(ids) { popups.tagEditor.get().edit(ids) }
    function bulkTags(ids) { popups.bulkTagsPopup.get().openFor(ids) }
    function matchTags(ids) { popups.matchPopup.get().openFor(ids, "") }
    function compareWith(ids, releaseId) { popups.matchPopup.get().openFor(ids, releaseId) } // straight to that release ("" = search)
    function artistPicture(name, item) { popups.artistPicturePopup.get().openFor(name, item) }
    function shareYear(info, title) { popups.sharePopup.get().openYear(info, title) }
    function shareLyrics() { popups.sharePopup.get().openLyrics() }
    function sendMusic(ids, title) { popups.sendPopup.get().openFor(ids, title) } // to a paired device
    function compareLibraries(deviceId) { goTo("compare"); LibraryCompare.open(deviceId) } // what each lacks of the other
    // what a paired device plays, with its controls ("" = the last one used, or one in reach)
    property string deviceFrom: "home" // (Back goes there)
    function openDevice(deviceId) {
        fullOpen = false
        if (section !== "device") deviceFrom = section
        goTo("device")
        DeviceRemote.open(deviceId)
    }
    function chooseMusicToSend(deviceId) { popups.sendPopup.get().openChooser(deviceId) }
    function renameFiles(ids) { popups.renamePopup.get().openFor(ids) }
    function convertSongs(ids, title) { popups.convertPopup.get().openFor(ids, title) } // into smaller files
    function openEqualizer() { popups.equalizerPopup.get().openIt() }
    function openOutputs(button) { popups.outputPopup.get().openAt(button) } // where the sound goes
    function openSpeed() { popups.speedPopup.get().openIt() }
    function measureLoudness(ids) { GainScanner.start(ids, false); goTo("settings") }
    function openSearch() { popups.globalSearch.get().openIt() }
    function cleanDuplicates() { popups.duplicatesPopup.get().openIt() }
    function saveLyrics() {
        const what = Lyrics.saveFormat === "lyricsfile" ? qsTr("Lyrics saved next to the song (Lyricsfile)") : qsTr("Lyrics saved next to the song (.lrc)")
        const why = Lyrics.saveToFile()
        if (why.length > 0) toast.showError(why, "", null)
        else notify(what)
    }
    function editLyrics() { popups.lyricsEditor.get().openIt() }
    function editRoman(line) { popups.romanEditor.get().openFor(line) } // fix how a line is spelled in Latin letters
    // the song's own lyrics -> LRCLIB (asks first: it is public and cannot be taken back from here)
    function publishLyrics() {
        const p = Lyrics.publishPreview()
        dialog.confirm(qsTr("Submit these lyrics to LRCLIB?"),
                          qsTr("\"%1\" by %2 (album: %3, %4 s), %5 lyrics of %6 lines, will be uploaded to lrclib.net, where anyone can use them. Only submit lyrics that are right for this exact recording. Kaiku cannot edit or remove an upload afterwards.")
                              .arg(p.title).arg(p.artist).arg(p.album.length > 0 ? p.album : qsTr("none")).arg(p.seconds)
                              .arg(p.kind === "words" ? qsTr("word-synced") : p.kind === "synced" ? qsTr("synced") : qsTr("plain")).arg(p.lines),
                          qsTr("Submit"), false, () => Lyrics.publish())
    }
    readonly property bool searchable: inDetail ? route.type !== "playlist" && route.type !== "top" : ["songs", "albums", "artists", "favorites"].includes(section)
    readonly property var searchTarget: inDetail ? Library.detail
                                      : section === "songs" ? Library.tracks
                                      : section === "albums" ? Library.albums
                                      : section === "artists" ? Library.artists
                                      : section === "favorites" ? Library.favorites : null
    readonly property var sectionTitles: ({home: qsTr("Home"), songs: qsTr("Library"), albums: qsTr("Albums"), artists: qsTr("Artists"),
                                           playlists: qsTr("Playlists"), favorites: qsTr("Favorites"), stats: qsTr("Stats"), year: qsTr("Year in review"), downloads: qsTr("Downloads"), settings: qsTr("Settings"), health: qsTr("Library health"), match: qsTr("Match on MusicBrainz"), compare: qsTr("Compare libraries"), device: qsTr("Other devices"), shortcuts: qsTr("Keyboard shortcuts")})

    function resetSearch() {
        searchOpen = false
        header.search.text = ""
        Library.tracks.filter = ""
        Library.albums.filter = ""
        Library.artists.filter = ""
        Library.favorites.filter = ""
        Library.detail.filter = ""
    }
    function openRoute(r) {
        if (r.type === "album") Library.openAlbum(r.key)
        else if (r.type === "artist") Library.openArtist(r.key)
        else if (r.type === "playlist") Library.openPlaylist(Number(r.key))
        else if (r.type === "smart") Library.openSmart(r.key)
        else if (r.type === "health") Library.openHealth(r.key)
        else if (r.type === "format") Library.openFormat(r.key)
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
            Library.closeDetail()
    }
    function goTo(name) {
        resetSearch()
        stack = []
        Library.closeDetail()
        section = name
    }
    function chooseFolder() { files.chooseFolder() }

    // Play a whole album / artist / playlist from a card, without opening it.
    // (Only called from top-level pages, where no detail page is showing.)
    function playAlbum(key) { Library.openAlbum(key); Player.playModel(Library.detail, 0); Library.closeDetail() }
    function playArtist(key) { Library.openArtist(key); Player.playModel(Library.detail, 0); Library.closeDetail() }
    function playSmart(id) { Library.openSmart(id); Player.playModel(Library.detail, 0); Library.closeDetail() }
    function playPlaylist(id) { Library.openPlaylist(id); Player.playModel(Library.detail, 0); Library.closeDetail() }

    function newPlaylist() {
        dialog.ask(qsTr("New playlist"), "", qsTr("Playlist name"), qsTr("Create"), name => {
            const id = Library.createPlaylist(name)
            if (id > 0)
                showPlaylist(id)
        })
    }
    function newSmart() { popups.smartEditor.get().openNew() }
    function editSmart(id) { popups.smartEditor.get().openFor(id) }
    function deleteSmart(id, name) {
        dialog.confirm(qsTr("Delete “%1”?").arg(name), qsTr("The songs stay in your library."),
                          qsTr("Delete"), true, () => Library.deleteSmartPlaylist(id))
    }
    function renamePlaylist(id, current) {
        dialog.ask(qsTr("Rename playlist"), current, qsTr("Playlist name"), qsTr("Rename"),
                      name => Library.renamePlaylist(id, name))
    }
    // "No local lyrics" -> look the songs up on LRCLIB and save what is found next to them
    function fetchLyrics(count) {
        dialog.confirm(qsTr("Fetch lyrics for %1 songs?").arg(count),
                          qsTr("Each song's title, first artist, album and length are sent to lrclib.net, one song at a time. What is found is saved next to the song as a .lrc file (or a Lyricsfile when it has word timings). Songs that already have lyrics of their own are left alone."),
                          qsTr("Fetch"), false, () => LyricsFetcher.start(Library.healthTrackIds("no-lyrics")))
    }

    // ---- playlists as files, and the backup of your data (DataFiles) ------------------------------
    function importPlaylist() { files.importPlaylist() }
    function exportPlaylist(id, name) { files.exportPlaylist(id, name) }
    function importPlaylistFile(path) { files.importPlaylistFile(path) }
    function exportPlaylistFile(id, path) { files.exportPlaylistFile(id, path) }
    function backupData() { files.backupData() }
    function backupFile(path) { files.backupFile(path) }
    function restoreData() { files.restoreData() }
    function restoreFile(path) { files.restoreFile(path) }
    // "No cover" -> find the albums' front covers (MusicBrainz + Cover Art Archive) and put them into the songs
    function fetchCovers(count) {
        dialog.confirm(qsTr("Look for covers for %1 songs?").arg(count),
                          qsTr("Each album's title and artist are sent to musicbrainz.org, one album at a time, and the picture is downloaded from coverartarchive.org. A cover that is found is written into the files of that album's songs that have none. Songs that already have a cover are left alone."),
                          qsTr("Look for covers"), false, () => CoverFetcher.start(Library.healthTrackIds("no-cover")))
    }
    function deletePlaylist(id, name) {
        dialog.confirm(qsTr("Delete “%1”?").arg(name), qsTr("The songs stay in your library."),
                          qsTr("Delete"), true, () => Library.deletePlaylist(id))
    }

    Connections {
        target: Library
        // the open playlist was deleted
        function onDetailGone() {
            win.stack = win.stack.slice(0, -1)
            if (win.inDetail)
                win.openRoute(win.route)
        }
    }



    DataFiles {
        id: files
        app: win
        toast: toast
    }
    AppWindows {
        id: popups
        anchors.fill: parent
        app: win
        onArtistPictureRequested: name => files.chooseArtistPicture(name)
    }

    // The accent colours follow the playing cover (Settings > Appearance); the surfaces stay Tokyo Night.
    Binding { target: Theme; property: "coverOn"; value: AppSettings.coverTheme }
    Binding { target: Theme; property: "coverPrimary"; value: CoverTheme.primary }
    Binding { target: Theme; property: "coverContainer"; value: CoverTheme.container }
    Binding { target: Theme; property: "coverTertiary"; value: CoverTheme.tertiary }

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
        collapsed: !win.compact && AppSettings.sidebarCollapsed
        width: win.compact ? 0 : collapsed ? 76 : 268
        Behavior on width { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
        section: win.inDetail ? "" : win.section
        onNavigate: (name) => win.goTo(name)
        onToggleCollapsed: AppSettings.sidebarCollapsed = !AppSettings.sidebarCollapsed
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
        HeaderBar {
            id: header
            app: win
            pages: pages
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
            }
            onMenuRequested: drawer.item.open()
            onDownloadOptionsRequested: button => popups.downloadOptions.get().openAt(button)
        }

        // --- pages -----------------------------------------------------------
        PageStack {
            id: pages
            app: win
            anchors {
                left: parent.left
                right: parent.right
                top: header.bottom
                topMargin: 12
                bottom: parent.bottom
            }
        }
    }

    // Puts the on-screen keyboard away and takes the focus off the search box.
    function dropSearchFocus() {
        if (!header.search.activeFocus) return
        header.search.focus = false
        win.contentItem.forceActiveFocus()
        Qt.inputMethod.hide()
    }

    // A touch anywhere but the search box puts the keyboard away. Platform watches every press in the window
    // (nothing is taken from what was touched), which works whatever the touched item does with the touch.
    Connections {
        target: Platform
        enabled: win.compact && header.search.activeFocus
        function onPressedAt(x, y) {
            const p = header.search.mapFromItem(null, x, y)
            if (!header.search.contains(p))
                win.dropSearchFocus()
        }
    }

    function focusPage() {
        if (inDetail) pages.detail.list.forceActiveFocus()
        else if (section === "songs") pages.songs.list.forceActiveFocus()
        else if (section === "favorites") pages.favorites.list.forceActiveFocus()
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
        onAlbumClicked: { win.fullOpen = false; win.showAlbum(Library.albumKeyOf(Player.currentId)) }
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

    Toast {
        id: toast
        objectName: "toast"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: playerBar.top
        anchors.bottomMargin: 16
    }
    Notices {
        app: win
        toast: toast
        popups: popups
    }


    FileDropArea {
        objectName: "fileDrop"
        anchors.fill: parent
        z: 900
    }

    DragLayer {
        id: dragLayer
        objectName: "dragLayer"
        anchors.fill: parent
        z: 1000
        fullOpen: win.fullOpen
    }

    AppShortcuts {
        app: win
        search: header.search
        typing: header.search.activeFocus || popups.dialog.opened
    }
}

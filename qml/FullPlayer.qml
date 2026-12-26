import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The full-screen player: the cover, heavily blurred, as the background; the
// cover with title, artist and album on the left; the lyrics on the right;
// translucent controls along the bottom, over the spectrum bars.
Item {
    id: root

    property bool open: false
    property var app            // the main window, for the song menu and links in the queue
    // the queue takes the place of the lyrics
    property bool queueOpen: false
    // A song with no lyrics (instrumental, or none found) has nothing to put on the right, so the
    // cover and the titles move to the middle. It is sticky while the next song's lyrics are being
    // looked up, so a run of songs without lyrics does not make the cover swing back and forth.
    property bool noLyrics: false
    // On a phone held upright the cover page, the lyrics and the queue are three pages of one screen. Held
    // sideways there is room for the desktop arrangement (cover on the left, lyrics or queue on the right).
    readonly property bool phone: platform.isMobile && width <= height
    readonly property bool touch: platform.isMobile   // a finger has no hover to wake the controls with
    property bool lyricsShown: false
    readonly property bool coverPage: !phone || !(lyricsShown || queueOpen)
    readonly property bool centered: phone || (noLyrics && !queueOpen)
    function updateNoLyrics() {
        const s = lyrics.status
        if (s === "none" || s === "instrumental")
            noLyrics = true
        else if (s === "ready" || s === "offline")
            noLyrics = false
    }
    Connections {
        target: lyrics
        function onChanged() { root.updateNoLyrics() }
    }
    signal closeRequested
    signal artistClicked(string name)
    signal albumClicked

    readonly property color ink: "#ffffff"
    readonly property color inkDim: Qt.rgba(1, 1, 1, 0.66)
    readonly property bool ready: player.hasCurrent

    // The controls (and the mouse cursor) fade out after a while without mouse movement.
    property int idleDelay: 5000
    property bool idle: false
    readonly property bool controlsShown: !idle
    function wake() {
        idle = false
        idleTimer.restart()
    }
    // the mouse cursor goes with the controls
    CursorHider {
        id: cursorHider
        hidden: root.idle && root.open
    }
    onOpenChanged: wake()
    Timer {
        id: idleTimer
        interval: root.idleDelay
        running: root.open && !root.touch
        onTriggered: root.idle = true
    }
    HoverHandler {
        // passive: sees every mouse movement without taking it from the controls
        property point last: Qt.point(-1, -1)
        onPointChanged: {
            // only real movement counts; the point is also re-sent when items move under a resting cursor
            const p = point.position
            if (Math.abs(p.x - last.x) + Math.abs(p.y - last.y) < 2)
                return
            last = p
            if (root.open)
                root.wake()
        }
    }

    visible: opacity > 0
    opacity: open ? 1 : 0
    Behavior on opacity {
        NumberAnimation { duration: 160 }
    }

    // Swipe down to close (a finger only). The whole screen follows the finger; lists inside (the lyrics, the
    // queue) and the sliders keep their own drags, because this handler does not take a drag over from them.
    property real dragOffset: 0
    transform: Translate { y: root.dragOffset }
    DragHandler {
        id: swipeDown
        objectName: "fullSwipeDown"
        target: null
        acceptedDevices: PointerDevice.TouchScreen
        xAxis.enabled: false
        grabPermissions: PointerHandler.ApprovesTakeOverByAnything
        onActiveTranslationChanged: {
            if (active)
                root.dragOffset = Math.max(0, activeTranslation.y)
        }
        onActiveChanged: {
            if (active)
                return
            const closing = root.dragOffset > Math.min(160, root.height * 0.2)
            settleBack.restart()
            if (closing)
                root.closeRequested()
        }
    }
    NumberAnimation {
        id: settleBack
        target: root
        property: "dragOffset"
        to: 0
        duration: 200
        easing.type: Easing.OutCubic
    }

    // --- background ----------------------------------------------------------
    Rectangle {
        anchors.fill: parent
        color: "#0a0a10"
        z: -3 // under both backdrop layers
    }
    // The blurred cover. A new song loads its cover into the hidden one of two layers and
    // fades it in over the old one once it is ready, so the background never flashes.
    readonly property string backdropSource: {
        library.coverRevision // asked again when a cover was edited
        return player.currentHasCover ? "image://cover/" + player.currentId + "?blur=1&v=" + library.coverVersion(player.currentId) : ""
    }
    property Item shownBackdrop: null     // the layer that is visible now
    property Item loadingBackdrop: null   // the layer a new cover is loading into
    function showBackdrop() {
        const want = backdropSource
        if (want === "") {
            loadingBackdrop = null
            backA.shown = false
            backB.shown = false
            shownBackdrop = null
            return
        }
        if (shownBackdrop && shownBackdrop.source.toString() === want && shownBackdrop.shown)
            return
        const layer = shownBackdrop === backA ? backB : backA
        loadingBackdrop = layer
        layer.source = want
        revealIfReady(layer)
    }
    function revealIfReady(layer) {
        if (layer !== loadingBackdrop || layer.status !== Image.Ready)
            return
        loadingBackdrop = null
        const old = shownBackdrop
        shownBackdrop = layer
        layer.z = -1 // above the other layer, still below everything else
        if (old)
            old.z = -2
        layer.fadeMs = old ? 700 : 0 // the very first cover appears at once; later ones fade over the old
        layer.shown = true
        if (old) {
            old.fadeMs = 700
            old.shown = false
        }
    }
    onBackdropSourceChanged: showBackdrop()
    // The cover on the left works the same way: the new one grows in over the old one, which
    // fades out and swells a little; the very first one appears at once.
    readonly property string coverSource: {
        library.coverRevision
        return player.currentHasCover ? "image://cover/" + player.currentId + "?r=0.05&v=" + library.coverVersion(player.currentId) : ""
    }
    property Item shownCover: null
    property Item loadingCover: null
    function showCover() {
        const want = coverSource
        if (want === "") {
            loadingCover = null
            for (const l of [coverA, coverB]) {
                l.leaving = true
                l.shown = false
            }
            shownCover = null
            return
        }
        if (shownCover && shownCover.source.toString() === want && shownCover.shown)
            return
        const layer = shownCover === coverA ? coverB : coverA
        loadingCover = layer
        layer.source = want
        revealCoverIfReady(layer)
    }
    function revealCoverIfReady(layer) {
        if (layer !== loadingCover || layer.status !== Image.Ready)
            return
        loadingCover = null
        const old = shownCover
        shownCover = layer
        layer.z = 1
        if (old)
            old.z = 0
        layer.fadeMs = old ? 600 : 0
        layer.snap = true     // start small, whatever it was doing before ...
        layer.leaving = false
        layer.snap = false    // ... and grow to full size from there
        layer.shown = true
        if (old) {
            old.fadeMs = 600
            old.leaving = true
            old.shown = false
        }
    }
    onCoverSourceChanged: showCover()

    Component.onCompleted: { showBackdrop(); showCover(); updateNoLyrics() }

    Image {
        id: backA
        objectName: "fullBackdropA"
        property bool shown: false
        property int fadeMs: 700
        z: -2
        anchors.fill: parent
        fillMode: Image.PreserveAspectCrop
        smooth: true
        asynchronous: true
        opacity: shown ? 1 : 0
        Behavior on opacity {
            NumberAnimation { duration: backA.fadeMs; easing.type: Easing.InOutQuad }
        }
        onStatusChanged: root.revealIfReady(backA)
    }
    Image {
        id: backB
        objectName: "fullBackdropB"
        property bool shown: false
        property int fadeMs: 700
        z: -2
        anchors.fill: parent
        fillMode: Image.PreserveAspectCrop
        smooth: true
        asynchronous: true
        opacity: shown ? 1 : 0
        Behavior on opacity {
            NumberAnimation { duration: backB.fadeMs; easing.type: Easing.InOutQuad }
        }
        onStatusChanged: root.revealIfReady(backB)
    }

    // keeps the text readable on any cover, darker towards the bottom
    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.rgba(0, 0, 0, 0.45) }
            GradientStop { position: 0.6; color: Qt.rgba(0, 0, 0, 0.55) }
            GradientStop { position: 1.0; color: Qt.rgba(0, 0, 0, 0.75) }
        }
    }

    // swallow clicks and wheel events: nothing behind this may react
    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
        enabled: !root.touch // on a phone it would take the finger from the swipe-down handler; the pages behind are disabled anyway
        onWheel: (wheel) => wheel.accepted = true
    }

    // --- spectrum ---------------------------------------------------------------
    Visualizer {
        id: bars
        objectName: "fullVisualizer"
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
        }
        height: Math.min(170, parent.height * 0.22)
        running: root.visible && player.playing
        analyzer: spectrum
        playback: player
        color: Qt.rgba(1, 1, 1, 0.30)
        style: appSettings.visualizerStyle
        paletteName: appSettings.visualizerPalette
        coverId: player.currentId
    }

    // how the spectrum looks: opens above the button beside the heart
    Popup {
        id: visMenu
        objectName: "visMenu"
        parent: root
        x: 20 + root.app.safeLeft
        y: root.height - height - 76 - root.app.safeBottom
        width: Math.min(440, root.width - 40)
        padding: 18
        focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle {
            radius: Theme.radiusL
            color: Theme.card
            border.color: Theme.outline
            border.width: 1
        }
        contentItem: VisualizerChoices {}
    }

    // --- cover + titles (left), lyrics (right) --------------------------------------
    Item {
        id: stage
        objectName: "fullStage"
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            bottom: bars.top   // the lyrics never reach the spectrum bars
            leftMargin: (root.phone ? 24 : Math.max(32, parent.width * 0.06)) + root.app.safeLeft
            rightMargin: (root.phone ? 24 : Math.max(32, parent.width * 0.05)) + root.app.safeRight
            topMargin: (root.phone ? 20 : root.touch ? 16 : 36) + root.app.safeTop
            bottomMargin: root.phone ? 12 : 28
        }

        Item {
            id: leftPane
            anchors {
                left: parent.left
                top: parent.top
                bottom: parent.bottom
            }
            width: root.phone ? parent.width : parent.width * 0.42
            opacity: root.coverPage ? 1 : 0
            visible: opacity > 0
            Behavior on opacity {
                NumberAnimation { duration: 250 }
            }

            readonly property real coverSize: Math.max(120, Math.min(width * 0.9, (height - 120), 560))

            ColumnLayout {
                id: leftColumn
                objectName: "fullLeftColumn"
                anchors.verticalCenter: parent.verticalCenter
                // on the left, or in the middle of the whole stage when there are no lyrics
                x: root.centered ? (stage.width - leftPane.coverSize) / 2 : 0
                width: leftPane.coverSize
                spacing: 18
                Behavior on x {
                    NumberAnimation { duration: 600; easing.type: Easing.InOutCubic }
                }

                Item {
                    Layout.preferredWidth: leftPane.coverSize
                    Layout.preferredHeight: leftPane.coverSize

                    Rectangle {
                        anchors.fill: parent
                        radius: leftPane.coverSize * 0.05
                        color: Qt.rgba(1, 1, 1, 0.08)
                        opacity: player.currentHasCover ? 0 : 1
                        visible: opacity > 0
                        Behavior on opacity {
                            NumberAnimation { duration: 350 }
                        }

                        Icon {
                            anchors.centerIn: parent
                            name: "note"
                            color: root.inkDim
                            size: parent.width * 0.3
                        }
                    }
                    Image {
                        id: coverA
                        objectName: "fullCoverA"
                        property bool shown: false
                        property bool leaving: false
                        property bool snap: false   // set the scale without animating it
                        property int fadeMs: 600
                        anchors.fill: parent
                        sourceSize: Qt.size(1120, 1120)
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        asynchronous: true
                        opacity: shown ? 1 : 0
                        scale: shown ? 1 : (leaving ? 1.07 : 0.9)
                        visible: opacity > 0
                        Behavior on opacity {
                            NumberAnimation { duration: coverA.fadeMs; easing.type: Easing.InOutQuad }
                        }
                        Behavior on scale {
                            enabled: !coverA.snap
                            NumberAnimation { duration: coverA.fadeMs; easing.type: Easing.OutCubic }
                        }
                        onStatusChanged: root.revealCoverIfReady(coverA)
                    }
                    Image {
                        id: coverB
                        objectName: "fullCoverB"
                        property bool shown: false
                        property bool leaving: false
                        property bool snap: false   // set the scale without animating it
                        property int fadeMs: 600
                        anchors.fill: parent
                        sourceSize: Qt.size(1120, 1120)
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                        asynchronous: true
                        opacity: shown ? 1 : 0
                        scale: shown ? 1 : (leaving ? 1.07 : 0.9)
                        visible: opacity > 0
                        Behavior on opacity {
                            NumberAnimation { duration: coverB.fadeMs; easing.type: Easing.InOutQuad }
                        }
                        Behavior on scale {
                            enabled: !coverB.snap
                            NumberAnimation { duration: coverB.fadeMs; easing.type: Easing.OutCubic }
                        }
                        onStatusChanged: root.revealCoverIfReady(coverB)
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4

                    // a title that is too long slides back and forth instead of being cut
                    Item {
                        id: titleBox
                        Layout.fillWidth: true
                        implicitHeight: titleLabel.implicitHeight
                        clip: true
                        Label {
                            id: titleLabel
                            objectName: "fullTitle"
                            text: root.ready ? player.title : qsTr("Nothing playing")
                            color: root.ink
                            font.pixelSize: root.phone ? 24 : 28
                            font.weight: Font.Bold
                        }
                        MarqueeShift {
                            target: titleLabel
                            contentWidth: titleLabel.implicitWidth
                            active: root.open
                        }
                    }
                    ArtistLinks {
                        objectName: "fullArtist"
                        Layout.fillWidth: true
                        visible: root.ready
                        names: { player.artist; return library.shownArtistsOf(player.currentId) }
                        fallback: player.artist
                        color: root.inkDim
                        hoverColor: root.ink
                        pixelSize: 17
                        marquee: true
                        onArtistClicked: (name) => root.artistClicked(name)
                    }
                    Label {
                        id: albumLabel
                        objectName: "fullAlbum"
                        Layout.fillWidth: true
                        visible: root.ready && player.album.length > 0
                        text: player.album
                        color: albumArea.containsMouse ? root.ink : root.inkDim
                        font.pixelSize: 15
                        font.underline: albumArea.containsMouse
                        elide: Text.ElideRight

                        MouseArea {
                            id: albumArea
                            width: Math.min(albumLabel.implicitWidth, albumLabel.width)
                            height: parent.height
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.albumClicked()
                        }
                    }
                }
            }
        }

        LyricsList {
            id: fullLyrics
            anchors {
                left: root.phone ? parent.left : leftPane.right
                leftMargin: root.phone ? 0 : 24
                right: parent.right
                top: parent.top
                bottom: parent.bottom
            }
            big: true
            onRomanRequested: line => root.app.editRoman(line)
            onDark: true
            prefix: "full"
            opacity: root.phone ? (root.lyricsShown && !root.queueOpen ? 1 : 0)
                                : root.centered || root.queueOpen ? 0 : 1
            visible: opacity > 0
            Behavior on opacity {
                NumberAnimation { duration: 350 }
            }
        }

        // the phone has no lyrics panel, so its buttons are here
        Row {
            anchors {
                right: parent.right
                rightMargin: 12
                top: parent.top
            }
            visible: root.phone && root.lyricsShown && !root.queueOpen && !root.app.landscape && lyrics.canEdit
            spacing: 4
            IconButton { // lyrics that came from LRCLIB, into a file next to the song
                objectName: "fullLyricsSave"
                visible: lyrics.canSave
                icon: "download"
                iconColor: root.inkDim
                onClicked: root.app.saveLyrics()
            }
            IconButton { // some lines as a picture
                objectName: "fullLyricsPicture"
                visible: lyrics.status === "ready"
                icon: "image"
                iconColor: root.inkDim
                onClicked: root.app.shareLyrics()
            }
            IconButton {
                objectName: "fullLyricsSubmit"
                visible: lyrics.canPublish
                enabled: lyrics.publishState !== "working"
                icon: "share"
                iconColor: root.inkDim
                onClicked: root.app.publishLyrics()
            }
            IconButton {
                objectName: "fullLyricsEdit"
                icon: "edit"
                iconColor: root.inkDim
                onClicked: root.app.editLyrics()
            }
        }

        FullQueue {
            id: fullQueue
            objectName: "fullQueue"
            anchors {
                left: root.phone ? parent.left : leftPane.right
                leftMargin: root.phone ? 0 : 24
                right: parent.right
                top: parent.top
                bottom: parent.bottom
            }
            app: root.app
            opacity: root.queueOpen ? 1 : 0
            visible: opacity > 0
            Behavior on opacity {
                NumberAnimation { duration: 350 }
            }
            onCloseRequested: root.queueOpen = false
        }
    }

    // --- controls ---------------------------------------------------------------
    Item {
        id: controls
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
        }
        height: (root.phone ? 168 : 104) + root.app.safeBottom
        opacity: root.controlsShown ? 1 : 0
        visible: opacity > 0
        Behavior on opacity {
            NumberAnimation { duration: 350 }
        }

        // left: back to the window, favorite
        RowLayout {
            anchors {
                left: parent.left
                leftMargin: 20 + root.app.safeLeft
                bottom: parent.bottom
                bottomMargin: 18 + root.app.safeBottom
            }
            spacing: 4

            IconButton {
                objectName: "fullClose"
                icon: "arrowDown"
                iconColor: root.ink
                onClicked: root.closeRequested()
            }
            IconButton {
                objectName: "fullVisualizerButton"
                icon: "chart"
                iconColor: root.ink
                onClicked: visMenu.opened ? visMenu.close() : visMenu.open()
            }
            IconButton {
                objectName: "fullFavorite"
                visible: root.ready
                readonly property bool favorite: library.favoritesRevision >= 0 && player.currentId >= 0
                                                 && library.isFavorite(player.currentId)
                icon: favorite ? "heartFilled" : "heart"
                iconColor: favorite ? Theme.error : root.ink
                onClicked: library.toggleFavorite(player.currentId)
            }
            IconButton {
                objectName: "fullDevices"
                visible: deviceSync.hasPaired
                icon: "devices"
                iconColor: root.ink
                onClicked: root.app.openDevice("")
            }
        }

        // centre: transport and seek
        ColumnLayout {
            anchors {
                horizontalCenter: parent.horizontalCenter
                bottom: parent.bottom
                bottomMargin: (root.phone ? 66 : 12) + root.app.safeBottom
            }
            width: root.phone ? parent.width - 40 : Math.min(560, parent.width - 440)
            spacing: 0

            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 8

                IconButton {
                    objectName: "fullShuffle"
                    icon: "shuffle"
                    active: player.shuffle
                    iconColor: active ? Theme.primary : root.inkDim
                    onClicked: player.shuffle = !player.shuffle
                }
                IconButton {
                    objectName: "fullPrevious"
                    icon: "previous"
                    iconSize: 26
                    iconColor: root.ink
                    enabled: player.queueLength > 0
                    onClicked: player.previous()
                }
                PlayButton {
                    objectName: "fullPlay"
                    implicitWidth: 52
                    implicitHeight: 52
                    playing: player.playing
                    enabled: player.queueLength > 0
                    onClicked: player.toggle()
                }
                IconButton {
                    objectName: "fullNext"
                    icon: "next"
                    iconSize: 26
                    iconColor: root.ink
                    enabled: player.queueLength > 0
                    onClicked: player.next()
                }
                IconButton {
                    objectName: "fullRepeat"
                    icon: player.repeatMode === 2 ? "repeatOne" : "repeat"
                    active: player.repeatMode !== 0
                    iconColor: active ? Theme.primary : root.inkDim
                    onClicked: player.cycleRepeat()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Label {
                    Layout.preferredWidth: 44
                    horizontalAlignment: Text.AlignRight
                    text: Theme.fmt(waveSeek.pressed ? waveSeek.value : seek.pressed ? seek.value : player.position)
                    color: root.inkDim
                    font.pixelSize: 12
                }
                WaveSlider {
                    id: waveSeek
                    objectName: "fullWaveSeek"
                    Layout.fillWidth: true
                    visible: appSettings.waveformSeek
                    from: 0
                    to: Math.max(1, player.duration)
                    enabled: root.ready
                    trackColor: Qt.rgba(1, 1, 1, 0.38)
                    fillColor: root.ink

                    Binding on value {
                        when: !waveSeek.pressed
                        value: player.position
                        restoreMode: Binding.RestoreNone
                    }
                    onPressedChanged: if (!pressed) player.seek(value)
                }
                PillSlider {
                    id: seek
                    objectName: "fullSeek"
                    visible: !appSettings.waveformSeek
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, player.duration)
                    enabled: root.ready
                    trackColor: Qt.rgba(1, 1, 1, 0.22)
                    fillColor: root.ink

                    Binding on value {
                        when: !seek.pressed
                        value: player.position
                        restoreMode: Binding.RestoreNone
                    }
                    onPressedChanged: if (!pressed) player.seek(value)
                }
                Label {
                    Layout.preferredWidth: 44
                    text: Theme.fmt(player.duration)
                    color: root.inkDim
                    font.pixelSize: 12
                }
            }
        }

        // right: volume
        RowLayout {
            anchors {
                right: parent.right
                rightMargin: 24 + root.app.safeRight
                bottom: parent.bottom
                bottomMargin: 18 + root.app.safeBottom
            }
            spacing: 4

            IconButton {
                objectName: "fullLyricsButton"
                visible: root.phone
                icon: "lyrics"
                active: root.lyricsShown && !root.queueOpen
                iconColor: active ? Theme.primary : root.ink
                onClicked: { root.queueOpen = false; root.lyricsShown = !root.lyricsShown }
            }
            IconButton {
                objectName: "fullQueueButton"
                icon: "queue"
                active: root.queueOpen
                iconColor: active ? Theme.primary : root.ink
                onClicked: root.queueOpen = !root.queueOpen
            }
            IconButton {
                id: volumeButton
                objectName: "fullVolumeButton"
                secondary: true // right click: where the sound goes
                onRightClicked: root.app.openOutputs(volumeButton)
                visible: !platform.isMobile // a phone has its volume keys
                icon: player.muted || player.volume === 0 ? "mute" : (player.volume < 0.4 ? "volumeLow" : "volume")
                iconColor: root.ink
                onClicked: player.toggleMute()
            }
            PillSlider {
                Layout.preferredWidth: 96
                objectName: "fullVolume"
                visible: root.width > 900 && !platform.isMobile
                trackHeight: 5
                handleHeight: 20
                from: 0
                to: 1
                trackColor: Qt.rgba(1, 1, 1, 0.22)
                fillColor: root.ink
                Binding on value {
                    value: player.muted ? 0 : player.volume
                    restoreMode: Binding.RestoreNone
                }
                onMoved: {
                    if (player.muted)
                        player.muted = false
                    player.volume = value
                }
            }
        }
    }
}

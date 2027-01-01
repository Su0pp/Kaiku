import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The now-playing bar, docked to the bottom edge of the window. Everything
// else (sidebar, pages, queue panel) ends above it.
Rectangle {
    id: root

    // phone: a one-line bar under the pages that opens the full player; absent when nothing plays
    property bool compact: false
    implicitHeight: compact ? (Player.hasCurrent ? 68 : 0) : 96
    color: Theme.card

    Rectangle { // hairline along the top edge
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
        }
        height: 1
        color: Theme.outline
    }

    readonly property bool ready: Player.hasCurrent

    property bool queueOpen: false
    property var dnd                 // the drag and drop layer: songs dropped on the queue button are queued
    property bool lyricsOpen: false
    signal queueClicked
    signal lyricsClicked
    signal outputClicked(Item button)
    signal miniClicked
    signal speedClicked
    signal devicesClicked
    signal artistClicked(string name)
    signal fullClicked

    // A plain Rectangle lets clicks and wheel events fall through to whatever is
    // behind it (a popup menu, say), so this catches them. It sits below the
    // controls, which still get their events.
    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.AllButtons
        onWheel: (wheel) => wheel.accepted = true
    }

    // --- the phone's bar -----------------------------------------------------------------
    Item {
        visible: root.compact
        anchors.fill: parent

        MouseArea { // the bar itself opens the full player
            objectName: "compactBarOpen"
            anchors.fill: parent
            onClicked: root.fullClicked()
        }
        Rectangle { // how far into the song
            anchors { left: parent.left; top: parent.top }
            height: 2
            width: parent.width * Math.min(1, Player.position / Math.max(1, Player.duration))
            color: Theme.primary
        }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 6
            spacing: 12

            Rectangle {
                Layout.preferredWidth: 48
                Layout.preferredHeight: 48
                radius: 12
                color: Theme.cardHigh
                clip: true
                Icon {
                    anchors.centerIn: parent
                    visible: compactArt.status !== Image.Ready
                    name: "note"
                    color: Theme.textMuted
                    size: 24
                }
                Image {
                    id: compactArt
                    anchors.fill: parent
                    source: { Library.coverRevision; return root.compact && Player.currentHasCover ? "image://cover/" + Player.currentId + "?r=0.29&v=" + Library.coverVersion(Player.currentId) : "" }
                    sourceSize: Qt.size(128, 128)
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                Label {
                    objectName: "compactBarTitle"
                    Layout.fillWidth: true
                    text: root.ready ? Player.title : ""
                    color: Theme.text
                    font.pixelSize: 15
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    text: root.ready ? Player.artist : ""
                    color: Theme.textDim
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
            }
            PlayButton {
                objectName: "compactPlayButton"
                implicitWidth: 48
                implicitHeight: 48
                playing: Player.playing
                onClicked: Player.toggle()
            }
            IconButton {
                objectName: "compactNextButton"
                implicitWidth: 48
                implicitHeight: 48
                icon: "next"
                iconSize: 26
                iconColor: Theme.text
                enabled: Player.queueLength > 1
                onClicked: Player.next()
            }
        }
    }

    RowLayout {
        visible: !root.compact
        anchors.fill: parent
        anchors.leftMargin: 24
        anchors.rightMargin: 32
        spacing: 16

        // --- now playing ---------------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 300
            Layout.minimumWidth: 150
            Layout.maximumWidth: 360
            spacing: 14

            Rectangle {
                Layout.preferredWidth: 64
                Layout.preferredHeight: 64
                radius: 18
                color: Theme.cardHigh
                clip: true

                Icon {
                    anchors.centerIn: parent
                    visible: art.status !== Image.Ready
                    name: "note"
                    color: Theme.textMuted
                    size: 30
                }
                Image {
                    id: art
                    anchors.fill: parent
                    source: { Library.coverRevision; return Player.currentHasCover ? "image://cover/" + Player.currentId + "?r=0.29&v=" + Library.coverVersion(Player.currentId) : "" }
                    sourceSize: Qt.size(160, 160)
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2

                Label {
                    Layout.fillWidth: true
                    text: root.ready ? Player.title : qsTr("Nothing playing")
                    color: root.ready ? Theme.text : Theme.textMuted
                    font.pixelSize: 16
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                ArtistLinks {
                    objectName: "barArtist"
                    Layout.fillWidth: true
                    visible: root.ready
                    names: { Player.artist; return Library.shownArtistsOf(Player.currentId) }
                    fallback: Player.artist
                    color: Theme.textDim
                    pixelSize: 13
                    onArtistClicked: (name) => root.artistClicked(name)
                }
            }

            IconButton {
                id: heart
                objectName: "favoriteButton"
                visible: root.ready
                // re-evaluated whenever a favorite changes or another song starts
                readonly property bool favorite: Library.favoritesRevision >= 0 && Player.currentId >= 0
                                                 && Library.isFavorite(Player.currentId)
                icon: favorite ? "heartFilled" : "heart"
                iconColor: favorite ? Theme.error : Theme.textDim
                implicitWidth: 40
                implicitHeight: 40
                onClicked: Library.toggleFavorite(Player.currentId)
            }
        }

        // --- transport + seek ----------------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 480
            Layout.minimumWidth: 230
            spacing: 2

            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 8

                IconButton {
                    objectName: "shuffleButton"
                    icon: "shuffle"
                    active: Player.shuffle
                    onClicked: Player.shuffle = !Player.shuffle
                }
                IconButton {
                    objectName: "previousButton"
                    icon: "previous"
                    iconSize: 26
                    iconColor: Theme.text
                    enabled: Player.queueLength > 0
                    onClicked: Player.previous()
                }
                PlayButton {
                    objectName: "playButton"
                    implicitWidth: 56
                    implicitHeight: 56
                    playing: Player.playing
                    enabled: Player.queueLength > 0
                    onClicked: Player.toggle()
                }
                IconButton {
                    objectName: "nextButton"
                    icon: "next"
                    iconSize: 26
                    iconColor: Theme.text
                    enabled: Player.queueLength > 0
                    onClicked: Player.next()
                }
                IconButton {
                    objectName: "repeatButton"
                    icon: Player.repeatMode === 2 ? "repeatOne" : "repeat"
                    active: Player.repeatMode !== 0
                    onClicked: Player.cycleRepeat()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 12

                Label {
                    Layout.preferredWidth: 44
                    horizontalAlignment: Text.AlignRight
                    text: Theme.fmt(seek.pressed ? seek.value : Player.position)
                    color: Theme.textMuted
                    font.pixelSize: 12
                }
                PillSlider {
                    id: seek
                    objectName: "seekSlider"
                    Layout.fillWidth: true
                    from: 0
                    to: Math.max(1, Player.duration)
                    enabled: root.ready

                    Binding on value {
                        when: !seek.pressed
                        value: Player.position
                        restoreMode: Binding.RestoreNone
                    }
                    onPressedChanged: if (!pressed) Player.seek(value)
                }
                Label {
                    Layout.preferredWidth: 44
                    text: Theme.fmt(Player.duration)
                    color: Theme.textMuted
                    font.pixelSize: 12
                }
            }
        }

        // --- queue + volume ------------------------------------------------
        // Fixed size: it never shrinks, the two sections around it flex instead.
        RowLayout {
            spacing: 4

            // the speed, when it is not the normal one
            Rectangle {
                objectName: "speedButton"
                implicitWidth: speedLabel.implicitWidth + 18
                implicitHeight: 30
                radius: 15
                color: Player.speed === 1 ? "transparent" : Theme.primaryContainer
                border.color: Player.speed === 1 ? Theme.outline : Theme.primary
                Label {
                    id: speedLabel
                    anchors.centerIn: parent
                    text: Theme.speedText(Player.speed)
                    color: Player.speed === 1 ? Theme.textMuted : Theme.text
                    font.pixelSize: 12
                    font.weight: Font.Medium
                }
                MouseArea {
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.speedClicked()
                }
            }
            IconButton {
                objectName: "lyricsButton"
                icon: "lyrics"
                active: root.lyricsOpen
                onClicked: root.lyricsClicked()
            }
            IconButton {
                id: queueButton
                objectName: "queueButton"
                icon: "queue"
                property bool dropActive: false
                active: root.queueOpen || dropActive
                Component.onCompleted: if (root.dnd) root.dnd.register(queueButton)
                Component.onDestruction: if (root.dnd) root.dnd.unregister(queueButton)
                function dndOver() { dropActive = true }
                function dndLeave() { dropActive = false }
                function dndDrop(dnd) { Player.enqueueIds(dnd.ids) }
                onClicked: root.queueClicked()
            }
            IconButton {
                id: volumeButton
                objectName: "volumeButton"
                secondary: true // right click: where the sound goes
                onRightClicked: root.outputClicked(volumeButton)
                icon: Player.muted || Player.volume === 0 ? "mute" : (Player.volume < 0.4 ? "volumeLow" : "volume")
                onClicked: Player.toggleMute()
            }
            PillSlider {
                Layout.preferredWidth: 96
                objectName: "volumeSlider"
                visible: root.width > 780 // narrow windows keep the mute button only
                trackHeight: 5
                handleHeight: 20
                from: 0
                to: 1
                Binding on value {
                    value: Player.muted ? 0 : Player.volume
                    restoreMode: Binding.RestoreNone
                }
                onMoved: {
                    if (Player.muted)
                        Player.muted = false
                    Player.volume = value
                }
            }
            IconButton { // what the phone plays, and going on there
                objectName: "devicesButton"
                visible: DeviceSync.hasPaired
                icon: "devices"
                onClicked: root.devicesClicked()
            }
            IconButton {
                objectName: "miniButton"
                icon: "miniPlayer"
                onClicked: root.miniClicked()
            }
            IconButton {
                objectName: "fullButton"
                icon: "fullscreen"
                onClicked: root.fullClicked()
            }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

Item {
    id: root

    required property int index
    required property var trackId
    required property string title
    required property string artist
    required property string album
    required property var duration
    required property bool hasCover
    required property var trackNo

    property string heading                // a small title above the row ("Now playing")
    property bool dimmed: false             // played rows in the queue
    readonly property real headingHeight: heading.length > 0 ? 40 : 0
    property bool showAlbum: true
    property bool numbered: false    // show the track number instead of the cover (album pages)
    readonly property bool phone: Platform.isMobile   // touch: no hover, no dragging, no album column
    readonly property bool isCurrent: Player.hasCurrent && Player.currentId === trackId
    readonly property bool isSelected: ListView.isCurrentItem
    // the artists as separate links (re-asked when the tags change)
    readonly property var artistNames: { artist; return Library.shownArtistsOf(trackId) }

    // phone: selecting several songs (see TrackList), and swiping a row for a quick action
    property bool selecting: false
    property bool checked: false
    property bool swipeEnabled: false
    property real swipeX: 0
    Behavior on swipeX {
        enabled: !swipe.active
        NumberAnimation { duration: 140; easing.type: Easing.OutCubic }
    }
    readonly property real swipeGo: 80      // far enough: the action happens when the finger lets go
    signal selectRequested
    signal toggled
    signal activated
    signal artistRequested(string name)
    signal albumRequested
    signal menuRequested(real x, real y)   // in this item's coordinates
    // dragging the row: where the pointer is, in window coordinates
    signal dragBegan
    signal dragMoved(real x, real y)
    signal dragEnded

    width: ListView.view ? ListView.view.width : 600
    height: 64 + headingHeight
    opacity: dimmed && !isCurrent ? 0.5 : 1

    Label {
        visible: root.heading.length > 0
        x: 8
        y: 8
        text: root.heading
        color: Theme.text
        font.pixelSize: 15
        font.weight: Font.Medium
    }

    // what a swipe shows behind the row: to the right "Add to queue", to the left the heart
    Rectangle {
        objectName: "swipeReveal"
        visible: root.swipeX !== 0
        anchors.fill: parent
        anchors.topMargin: 2 + root.headingHeight
        anchors.bottomMargin: 2
        radius: Theme.radiusM
        color: root.swipeX > 0 ? Theme.primaryContainer : Theme.alpha(Theme.error, 0.35)
        // (one icon for each thing it can show: an icon that changes its glyph is rebuilt, which is slow and fragile)
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            x: 20
            visible: root.swipeX > 0
            name: "addQueue"
            color: Theme.text
            opacity: Math.min(1, Math.abs(root.swipeX) / root.swipeGo)
        }
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            x: parent.width - width - 20
            visible: root.swipeX < 0
            name: "heart"
            color: Theme.text
            opacity: Math.min(1, Math.abs(root.swipeX) / root.swipeGo)
        }
    }

    Item {
    id: body
    anchors.fill: parent
    transform: Translate { x: root.swipeX }

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 2 + root.headingHeight
        anchors.bottomMargin: 2
        radius: Theme.radiusM
        color: root.checked ? Theme.alpha(Theme.primaryContainer, 0.7)
                            : root.isCurrent ? Theme.alpha(Theme.primaryContainer, 0.45)
                              : root.isSelected ? Theme.cardHigh
                              : hover.hovered ? Theme.card : "transparent"
        Behavior on color {
            ColorAnimation { duration: 120 }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.topMargin: root.headingHeight
        anchors.leftMargin: 8
        anchors.rightMargin: 20
        spacing: 14

        // while selecting: the circle that says whether the song is in
        Rectangle {
            objectName: "selectCheck"
            visible: root.selecting
            Layout.preferredWidth: 24
            Layout.preferredHeight: 24
            radius: 12
            color: root.checked ? Theme.primary : "transparent"
            border.width: 2
            border.color: root.checked ? Theme.primary : Theme.textMuted
            Icon {
                anchors.centerIn: parent
                size: 16
                visible: root.checked
                name: "check"
                color: Theme.textOnPrimary
            }
        }
        CoverImage {
            Layout.preferredWidth: root.numbered ? 36 : 48
            Layout.preferredHeight: 48
            visible: !root.numbered
            trackId: root.hasCover ? root.trackId : 0
            rounding: 0.25
            pixels: 96
        }
        Label {
            Layout.preferredWidth: 36
            visible: root.numbered
            horizontalAlignment: Text.AlignHCenter
            text: root.trackNo > 0 ? root.trackNo : "–"
            color: root.isCurrent ? Theme.primary : Theme.textMuted
            font.pixelSize: 14
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.preferredWidth: 3
            spacing: 1

            Label {
                Layout.fillWidth: true
                text: root.title
                color: root.isCurrent ? Theme.primary : Theme.text
                font.pixelSize: 15
                font.weight: root.isCurrent ? Font.Medium : Font.Normal
                elide: Text.ElideRight
            }
            ArtistLinks {
                Layout.fillWidth: true
                names: root.artistNames
                fallback: root.artist
                color: Theme.textMuted
                pixelSize: 13
                onArtistClicked: (name) => root.artistRequested(name)
            }
        }

        Label {
            id: albumLabel
            objectName: "albumLink"
            Layout.fillWidth: true
            Layout.preferredWidth: 2
            visible: root.showAlbum && !root.phone
            text: root.album
            color: albumArea.containsMouse ? Theme.text : Theme.textDim
            font.pixelSize: 13
            font.underline: albumArea.containsMouse
            elide: Text.ElideRight

            // only the words are the link, not the empty space to the right
            MouseArea {
                id: albumArea
                width: Math.min(albumLabel.implicitWidth, albumLabel.width)
                height: parent.height
                enabled: root.album.length > 0
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.albumRequested()
            }
        }

        Label {
            Layout.preferredWidth: 52
            horizontalAlignment: Text.AlignRight
            text: Theme.fmt(root.duration)
            color: Theme.textMuted
            font.pixelSize: 13
        }

        IconButton {
            objectName: "moreButton"
            implicitWidth: 36
            implicitHeight: 36
            icon: "more"
            iconSize: 20
            visible: !root.selecting
            opacity: root.phone || hover.hovered || root.isSelected ? 1 : 0
            onClicked: root.menuRequested(x + width / 2, y + height)
        }
    }

    }   // body

    HoverHandler {
        id: hover
        cursorShape: Qt.PointingHandCursor
    }
    DragHandler {
        id: dragger
        objectName: "rowDrag"
        enabled: !root.phone   // a finger drags to scroll
        acceptedButtons: Qt.LeftButton
        target: null
        dragThreshold: 8
        onActiveChanged: {
            if (active) {
                root.dragBegan()
                root.dragMoved(centroid.scenePosition.x, centroid.scenePosition.y)
            } else {
                root.dragEnded()
            }
        }
        onCentroidChanged: if (active) root.dragMoved(centroid.scenePosition.x, centroid.scenePosition.y)
    }
    TapHandler {
        // (a finger has no buttons: Qt would count its tap as this one, so only mice are asked)
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        acceptedButtons: Qt.RightButton
        onTapped: (point) => {
            if (root.ListView.view)
                root.ListView.view.currentIndex = root.index
            root.menuRequested(point.position.x, point.position.y)
        }
    }
    TapHandler { // a long press on a finger: on a phone it starts selecting songs, elsewhere it opens the menu
        acceptedDevices: PointerDevice.TouchScreen
        onLongPressed: {
            if (root.ListView.view)
                root.ListView.view.currentIndex = root.index
            if (root.phone && root.swipeEnabled) {
                if (!root.selecting) root.selectRequested()
            } else {
                root.menuRequested(point.position.x, point.position.y)
            }
        }
    }
    // a finger drags the row sideways: right adds the song to the queue, left hearts it
    DragHandler {
        id: swipe
        objectName: "rowSwipe"
        enabled: root.phone && root.swipeEnabled && !root.selecting
        acceptedDevices: PointerDevice.TouchScreen
        target: null
        yAxis.enabled: false
        xAxis.minimum: -120
        xAxis.maximum: 120
        dragThreshold: 12
        onTranslationChanged: if (active) root.swipeX = Math.max(-120, Math.min(120, translation.x))
        onActiveChanged: {
            if (active) return
            const dx = root.swipeX
            root.swipeX = 0
            // (find the window's notify first: on the favorites page the row disappears as soon as the
            // heart is taken off, and a row that is gone cannot reach it any more)
            const v = root.ListView.view
            const win = v ? v.app : null
            const say = text => { if (win) win.notify(text) }
            if (dx >= root.swipeGo) {
                const title = root.title
                Player.enqueueIds([root.trackId])
                say(qsTr("Added “%1” to the queue").arg(title))
            } else if (dx <= -root.swipeGo) {
                const was = Library.isFavorite(root.trackId)
                Library.toggleFavorite(root.trackId)
                say(was ? qsTr("Removed from favorites") : qsTr("Added to favorites"))
            }
        }
    }
    TapHandler {
        acceptedButtons: Qt.LeftButton
        onTapped: {
            if (root.selecting) {
                root.toggled()
                return
            }
            if (root.ListView.view)
                root.ListView.view.currentIndex = root.index
            root.activated()
        }
    }
}

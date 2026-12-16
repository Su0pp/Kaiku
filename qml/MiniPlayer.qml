import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

// A small window for the song that is playing: cover, name, the line being sung, a seek bar and the
// transport. It stays above other windows (a compositor may ignore that), and is moved by dragging
// anywhere on it. "Expand" (or Esc) brings the big window back.
Window {
    id: mw

    signal expandRequested

    title: "Kaiku Mini" // a steady name, so a window rule can find it
    width: 400
    height: 156
    minimumWidth: 340
    minimumHeight: 150
    maximumHeight: 220
    color: "transparent"
    flags: Qt.Window | Qt.FramelessWindowHint | ((typeof appSettings === "undefined" || appSettings.miniOnTop) ? Qt.WindowStaysOnTopHint : 0)

    readonly property string sung: lyrics.status === "ready" && lyrics.synced && lyrics.currentLine >= 0 ? lyrics.lineText(lyrics.currentLine) : ""

    // the window has no frame of its own, so the edges resize it
    Rectangle {
        id: frame
        anchors.fill: parent
        radius: 20
        color: Theme.bg
        border.color: Theme.outline
        border.width: 1
        clip: true

        // dragging anywhere moves the window
        DragHandler {
            target: null
            onActiveChanged: if (active) mw.startSystemMove()
        }

        RowLayout {
            anchors.fill: parent
            anchors.margins: 14
            spacing: 14

            CoverImage {
                objectName: "miniCover"
                Layout.preferredWidth: 112
                Layout.preferredHeight: 112
                Layout.alignment: Qt.AlignVCenter
                trackId: player.hasCurrent ? player.currentId : 0
                rounding: 0.14
                pixels: 256
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 2

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 2
                    Label {
                        objectName: "miniTitle"
                        Layout.fillWidth: true
                        text: player.hasCurrent ? player.title : qsTr("Nothing playing")
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    IconButton {
                        objectName: "miniPin"
                        implicitWidth: 28
                        implicitHeight: 28
                        iconSize: 15
                        icon: "pin"
                        active: appSettings.miniOnTop
                        onClicked: appSettings.miniOnTop = !appSettings.miniOnTop
                    }
                    IconButton {
                        objectName: "miniExpand"
                        implicitWidth: 28
                        implicitHeight: 28
                        iconSize: 15
                        icon: "expand"
                        onClicked: mw.expandRequested()
                    }
                }
                Label {
                    objectName: "miniArtist"
                    Layout.fillWidth: true
                    text: player.hasCurrent ? player.artist : ""
                    color: Theme.textDim
                    font.pixelSize: 13
                    elide: Text.ElideRight
                }
                Label {
                    objectName: "miniLyric"
                    Layout.fillWidth: true
                    text: mw.sung
                    color: Theme.primary
                    font.pixelSize: 13
                    elide: Text.ElideRight
                    opacity: text.length > 0 ? 1 : 0
                    Behavior on opacity {
                        NumberAnimation { duration: 160 }
                    }
                }
                Item {
                    Layout.fillHeight: true
                }

                // seek: a click or a drag on the thin bar
                Item {
                    Layout.fillWidth: true
                    implicitHeight: 14
                    Rectangle {
                        id: track
                        anchors.verticalCenter: parent.verticalCenter
                        width: parent.width
                        height: 4
                        radius: 2
                        color: Theme.cardHigh
                        Rectangle {
                            objectName: "miniProgress"
                            width: player.duration > 0 ? parent.width * Math.min(1, (seekArea.pressed ? seekArea.pos : player.position) / player.duration) : 0
                            height: parent.height
                            radius: 2
                            color: Theme.primary
                        }
                    }
                    MouseArea {
                        id: seekArea
                        objectName: "miniSeek"
                        anchors.fill: parent
                        enabled: player.hasCurrent && player.duration > 0
                        property real pos: 0
                        function at(x) { return Math.max(0, Math.min(1, x / width)) * player.duration }
                        onPressed: (m) => pos = at(m.x)
                        onPositionChanged: (m) => pos = at(m.x)
                        onReleased: player.seek(pos)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    IconButton {
                        objectName: "miniPrevious"
                        implicitWidth: 36
                        implicitHeight: 36
                        icon: "previous"
                        iconColor: Theme.text
                        onClicked: player.previous()
                    }
                    PlayButton {
                        objectName: "miniPlay"
                        implicitWidth: 44
                        implicitHeight: 44
                        playing: player.playing
                        enabled: player.hasCurrent
                        onClicked: player.toggle()
                    }
                    IconButton {
                        objectName: "miniNext"
                        implicitWidth: 36
                        implicitHeight: 36
                        icon: "next"
                        iconColor: Theme.text
                        onClicked: player.next()
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    Label {
                        text: Theme.fmt(player.position) + " / " + Theme.fmt(player.duration)
                        color: Theme.textMuted
                        font.pixelSize: 12
                    }
                }
            }
        }
    }

    // the edges and corners resize
    Repeater {
        model: [
            {edges: Qt.LeftEdge, x: 0, y: 8, w: 6, h: -16, cur: Qt.SizeHorCursor},
            {edges: Qt.RightEdge, x: -6, y: 8, w: 6, h: -16, cur: Qt.SizeHorCursor},
            {edges: Qt.BottomEdge, x: 8, y: -6, w: -16, h: 6, cur: Qt.SizeVerCursor},
            {edges: Qt.RightEdge | Qt.BottomEdge, x: -12, y: -12, w: 12, h: 12, cur: Qt.SizeFDiagCursor},
            {edges: Qt.LeftEdge | Qt.BottomEdge, x: 0, y: -12, w: 12, h: 12, cur: Qt.SizeBDiagCursor}
        ]
        delegate: MouseArea {
            required property var modelData
            x: modelData.x < 0 ? mw.width + modelData.x : modelData.x
            y: modelData.y < 0 ? mw.height + modelData.y : modelData.y
            width: modelData.w < 0 ? mw.width + modelData.w : modelData.w
            height: modelData.h < 0 ? mw.height + modelData.h : modelData.h
            cursorShape: modelData.cur
            onPressed: mw.startSystemResize(modelData.edges)
        }
    }

    AppShortcut {
        action: "playPause"
        onActivated: player.toggle()
    }
    Shortcut {
        sequence: "Escape"
        onActivated: mw.expandRequested()
    }
    onClosing: (close) => {
        close.accepted = false // Main puts the big window back first, then hides this one
        mw.expandRequested()
    }
}

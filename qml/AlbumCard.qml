import QtQuick
import QtQuick.Controls.Basic

// A cover card for the album, artist and playlist grids.
Item {
    id: root

    property real side: 176              // card width
    property int coverTrackId: 0
    property string artist: ""          // an artist's card: their picture
    property string title
    property string subtitle
    property bool circle: false
    property string fallbackIcon: "album"
    property bool showPlay: false
    property bool dropActive: false      // a song is being dragged over the card
    signal clicked
    signal playClicked

    width: side
    height: side + 62

    Rectangle {
        anchors.fill: parent
        anchors.margins: 2
        radius: Theme.radiusM
        color: root.dropActive ? Theme.alpha(Theme.primary, 0.16) : hover.hovered ? Theme.card : "transparent"
        border.width: root.dropActive ? 2 : 0
        border.color: Theme.primary
        Behavior on color {
            ColorAnimation { duration: 120 }
        }
    }

    MouseArea {
        anchors.fill: parent
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }

    Column {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 10

        CoverImage {
            id: cover
            width: parent.width
            height: width
            trackId: root.coverTrackId
            artist: root.artist
            rounding: root.circle ? 0.5 : 0.12
            pixels: 360
            fallbackIcon: root.fallbackIcon

            Rectangle {
                visible: root.showPlay
                width: 48
                height: 48
                radius: 24
                anchors {
                    right: parent.right
                    bottom: parent.bottom
                    margins: 10
                }
                color: Theme.primary
                opacity: hover.hovered ? 1 : 0
                scale: playArea.pressed ? 0.94 : 1
                Behavior on opacity {
                    NumberAnimation { duration: 120 }
                }

                Icon {
                    anchors.centerIn: parent
                    name: "play"
                    size: 26
                    color: Theme.textOnPrimary
                }
                MouseArea {
                    id: playArea
                    objectName: "cardPlay"
                    anchors.fill: parent
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.playClicked()
                }
            }
        }
        Column {
            width: parent.width
            spacing: 2

            Label {
                width: parent.width
                horizontalAlignment: root.circle ? Text.AlignHCenter : Text.AlignLeft
                text: root.title
                color: Theme.text
                font.pixelSize: 14
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                horizontalAlignment: root.circle ? Text.AlignHCenter : Text.AlignLeft
                text: root.subtitle
                color: Theme.textMuted
                font.pixelSize: 12
                elide: Text.ElideRight
            }
        }
    }

    HoverHandler {
        id: hover
    }
}

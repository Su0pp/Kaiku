import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// One line of a most-played list: rank, cover, title and subtitle, play count.
Rectangle {
    id: root

    property int rank: 1
    property int coverTrackId: 0
    property string artist: ""       // a row about an artist: their picture
    property string title
    property string subtitle
    property int plays: 0
    property real coverRounding: 0.2
    property string fallbackIcon: "note"
    property int coverSize: 44
    signal clicked

    implicitHeight: coverSize + 12
    radius: Theme.radiusS
    color: area.containsMouse ? Theme.alpha(Theme.text, 0.06) : "transparent"

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 8
        anchors.rightMargin: 12
        spacing: 12

        Label {
            Layout.preferredWidth: 22
            text: (root.rank < 10 ? "0" : "") + root.rank
            color: Theme.textMuted
            font.pixelSize: 12
            horizontalAlignment: Text.AlignHCenter
        }
        CoverImage {
            Layout.preferredWidth: root.coverSize
            Layout.preferredHeight: root.coverSize
            trackId: root.coverTrackId
            artist: root.artist
            rounding: root.coverRounding
            fallbackIcon: root.fallbackIcon
            pixels: 96
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            Label {
                Layout.fillWidth: true
                text: root.title
                color: Theme.text
                font.pixelSize: 14
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Label {
                Layout.fillWidth: true
                visible: root.subtitle.length > 0
                text: root.subtitle
                color: Theme.textMuted
                font.pixelSize: 12
                elide: Text.ElideRight
            }
        }
        ColumnLayout {
            spacing: 0
            Label {
                Layout.alignment: Qt.AlignRight
                text: root.plays
                color: Theme.text
                font.pixelSize: 18
                font.weight: Font.Medium
            }
            Label {
                Layout.alignment: Qt.AlignRight
                text: root.plays === 1 ? qsTr("play") : qsTr("plays")
                color: Theme.textMuted
                font.pixelSize: 10
            }
        }
    }

    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: root.clicked()
    }
}

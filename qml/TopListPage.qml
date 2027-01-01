import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// "View All" of a most-played card: the whole ranking of songs, albums or artists.
Item {
    id: root

    property var app
    property string kind: "songs"   // songs | albums | artists
    property var rows: []
    readonly property alias list: list
    readonly property var titles: ({songs: qsTr("Most played songs"), albums: qsTr("Most played albums"),
                                    artists: qsTr("Most played artists")})
    readonly property real rounding: kind === "artists" ? 0.5 : 0.2
    readonly property string fallbackIcon: kind === "artists" ? "person" : kind === "albums" ? "album" : "note"

    function refresh() {
        rows = kind === "songs" ? Library.topSongs() : kind === "albums" ? Library.topAlbums() : Library.topArtists()
    }
    // asked again while the page is showing (a play was counted) and when it is opened
    Connections {
        target: Library
        function onStatsChanged() { if (root.visible) root.refresh() }
    }
    onVisibleChanged: if (visible) refresh()
    Component.onCompleted: if (visible) refresh()
    onKindChanged: if (visible) refresh()

    function activate(i) {
        if (i < 0 || i >= rows.length)
            return
        if (kind === "songs")
            Player.playIds(rows.map(r => Number(r.key)), i)
        else if (kind === "albums")
            app.showAlbum(rows[i].key)
        else
            app.showArtist(rows[i].key)
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            spacing: 12

            Label {
                text: root.titles[root.kind]
                color: Theme.text
                font.pixelSize: 24
                font.weight: Font.Medium
            }
            Label {
                Layout.alignment: Qt.AlignBottom
                Layout.bottomMargin: 4
                visible: root.rows.length > 0
                text: root.rows.length
                color: Theme.textMuted
                font.pixelSize: 14
            }
        }

        ListView {
            id: list
            objectName: "topList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 6
            clip: true
            model: root.rows
            boundsBehavior: Flickable.StopAtBounds
            currentIndex: -1
            visible: root.rows.length > 0
            ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
            WheelScroll { view: list }
            footer: Item {
                width: list.width
                height: root.app ? root.app.barSpace : 12
            }

            delegate: StatsRow {
                required property int index
                required property var modelData
                objectName: "topListRow"
                width: ListView.view.width
                implicitHeight: 64
                coverSize: 48
                rank: index + 1
                coverTrackId: modelData.coverTrackId || 0
                artist: root.kind === "artists" ? modelData.key || "" : ""
                title: modelData.title
                subtitle: modelData.subtitle
                plays: modelData.plays
                coverRounding: root.rounding
                fallbackIcon: root.fallbackIcon
                onClicked: root.activate(index)
            }
        }
    }

    EmptyState {
        anchors.centerIn: parent
        visible: root.rows.length === 0
        icon: "chart"
        title: qsTr("Nothing played yet")
        subtitle: qsTr("A song counts once you have listened to 30 seconds of it, or half of it if it is shorter.")
    }
}

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// "Most played songs / albums / artists": the number one in a tinted box, then
// the rest of the top ten. `rows` come from library.topSongs() & co.
Rectangle {
    id: root

    property string heading
    property string icon: "note"
    property string kind: "songs"       // songs | albums | artists
    property var rows: []
    property int shown: 10
    property bool showViewAll: true
    signal viewAll
    signal rowClicked(int index)

    readonly property real rounding: kind === "artists" ? 0.5 : 0.2
    readonly property string fallbackIcon: kind === "artists" ? "person" : kind === "albums" ? "album" : "note"

    radius: Theme.radiusM
    color: Theme.surface
    border.width: 1
    border.color: Theme.alpha(Theme.outline, 0.7)
    implicitHeight: col.implicitHeight + 32

    ColumnLayout {
        id: col
        anchors.fill: parent
        anchors.margins: 16
        spacing: 8

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Rectangle {
                implicitWidth: 40
                implicitHeight: 40
                radius: 14
                color: Theme.card
                Icon {
                    anchors.centerIn: parent
                    name: root.icon
                    color: Theme.textDim
                    size: 20
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Label {
                    Layout.fillWidth: true
                    text: root.heading
                    color: Theme.text
                    font.pixelSize: 16
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                }
                Label {
                    text: qsTr("TOP %1").arg(root.shown)
                    color: Theme.textMuted
                    font.pixelSize: 11
                    font.letterSpacing: 0.8
                }
            }
            Rectangle {
                id: viewAllButton
                visible: root.showViewAll
                objectName: "viewAll_" + root.kind
                implicitWidth: viewAllLabel.implicitWidth + 28
                implicitHeight: 32
                radius: 16
                color: viewAllArea.containsMouse ? Theme.cardHigh : Theme.card
                Label {
                    id: viewAllLabel
                    anchors.centerIn: parent
                    text: qsTr("View All")
                    color: Theme.text
                    font.pixelSize: 13
                    font.weight: Font.Medium
                }
                MouseArea {
                    id: viewAllArea
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.viewAll()
                }
            }
        }

        // number one
        Rectangle {
            id: hero
            objectName: "topHero_" + root.kind
            Layout.fillWidth: true
            Layout.topMargin: 4
            visible: root.rows.length > 0
            implicitHeight: 92
            radius: Theme.radiusM - 4
            color: heroArea.containsMouse ? Theme.cardHigh : Theme.card

            readonly property var row: root.rows.length > 0 ? root.rows[0] : ({})

            RowLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 14

                CoverImage {
                    Layout.preferredWidth: 68
                    Layout.preferredHeight: 68
                    trackId: hero.row.coverTrackId || 0
                    artist: root.kind === "artists" ? hero.row.key || "" : ""
                    rounding: root.rounding
                    fallbackIcon: root.fallbackIcon
                    pixels: 160
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label {
                        Layout.fillWidth: true
                        text: hero.row.title || ""
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: hero.row.subtitle || ""
                        color: Theme.textMuted
                        font.pixelSize: 12
                        elide: Text.ElideRight
                    }
                    Row {
                        Layout.topMargin: 2
                        spacing: 4
                        Label {
                            text: hero.row.plays || 0
                            color: Theme.text
                            font.pixelSize: 28
                            font.weight: Font.Medium
                        }
                        Label {
                            anchors.baseline: parent.children[0].baseline
                            text: (hero.row.plays || 0) === 1 ? qsTr("play") : qsTr("plays")
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                    }
                }
                Label {
                    Layout.alignment: Qt.AlignTop
                    text: qsTr("TOP 1")
                    color: Theme.textDim
                    font.pixelSize: 11
                    font.weight: Font.Medium
                    font.letterSpacing: 0.8
                }
            }
            MouseArea {
                id: heroArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.rowClicked(0)
            }
        }

        Column { // (not straight in the layout: rows that change while hidden can crash it, Qt 6.4)
            Layout.fillWidth: true
            visible: topRows.count > 0
            spacing: 8
            Repeater {
                id: topRows
                model: Math.max(0, Math.min(root.rows.length, root.shown) - 1)

                delegate: StatsRow {
                    required property int index
                    readonly property var row: root.rows[index + 1]
                    objectName: "topRow_" + root.kind
                    width: parent ? parent.width : 0
                    rank: index + 2
                    coverTrackId: row.coverTrackId || 0
                    artist: root.kind === "artists" ? row.key || "" : ""
                    title: row.title
                    subtitle: row.subtitle
                    plays: row.plays
                    coverRounding: root.rounding
                    fallbackIcon: root.fallbackIcon
                    onClicked: root.rowClicked(index + 1)
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.topMargin: 24
            Layout.bottomMargin: 24
            visible: root.rows.length === 0
            text: qsTr("Nothing played yet")
            color: Theme.textMuted
            font.pixelSize: 14
            horizontalAlignment: Text.AlignHCenter
        }
    }
}

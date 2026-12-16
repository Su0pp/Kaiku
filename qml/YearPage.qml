import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Your year in music: how long you listened, what you played most, when, and a few highlights.
// Built from the listens of one calendar year (library.yearInReview).
Item {
    id: root

    property var app
    property int year: 0                // 0 = the newest year with listens
    property var info: ({})
    readonly property alias flick: flick
    readonly property var years: info.years || []
    readonly property bool hasPlays: (info.plays || 0) > 0
    readonly property bool phone: !!app && app.compact

    function refresh() {
        info = library.yearInReview(year)
    }
    Connections {
        target: library
        function onStatsChanged() { if (root.visible) root.refresh() }
    }
    onVisibleChanged: if (visible) refresh()
    onYearChanged: refresh()
    Component.onCompleted: refresh()

    // the year shown, and the years either side that have listens
    readonly property int shownYear: info.year || new Date().getFullYear()
    readonly property int yearIndex: years.indexOf(shownYear)
    readonly property bool hasOlder: yearIndex >= 0 && yearIndex < years.length - 1
    readonly property bool hasNewer: yearIndex > 0
    function older() { if (hasOlder) year = years[yearIndex + 1] }
    function newer() { if (hasNewer) year = years[yearIndex - 1] }

    // --- formatting ----------------------------------------------------------------
    readonly property var monthNames: [qsTr("Jan"), qsTr("Feb"), qsTr("Mar"), qsTr("Apr"), qsTr("May"), qsTr("Jun"),
                                       qsTr("Jul"), qsTr("Aug"), qsTr("Sep"), qsTr("Oct"), qsTr("Nov"), qsTr("Dec")]
    function durationParts(ms) {
        const minutes = Math.round(ms / 60000)
        const d = Math.floor(minutes / 1440)
        const h = Math.floor((minutes % 1440) / 60)
        const m = minutes % 60
        if (d > 0) return [{value: d, unit: d === 1 ? qsTr("day") : qsTr("days")}, {value: h, unit: "h"}]
        return h > 0 ? [{value: h, unit: "h"}, {value: m, unit: "m"}] : [{value: m, unit: "m"}]
    }
    function dateText(iso) {
        if (!iso) return ""
        const p = iso.split("-")
        return Qt.formatDate(new Date(Number(p[0]), Number(p[1]) - 1, Number(p[2])), "d MMMM")
    }
    function peakHour() {
        const h = info.hours || []
        let best = -1
        for (let i = 0; i < h.length; ++i)
            if (h[i] > 0 && (best < 0 || h[i] > h[best])) best = i
        return best < 0 ? "" : (best < 10 ? "0" : "") + best + ":00"
    }
    function plural(n, one, many) { return n === 1 ? one : many }

    component Tile: Rectangle {
        id: tile
        property string label
        property string value
        property string sub
        property string icon: "chart"
        implicitHeight: 84
        radius: Theme.radiusM - 4
        color: Theme.surface
        border.width: 1
        border.color: Theme.alpha(Theme.outline, 0.7)
        clip: true
        Icon {
            anchors.right: parent.right
            anchors.rightMargin: -6
            anchors.bottom: parent.bottom
            anchors.bottomMargin: -8
            name: tile.icon
            size: 58
            color: Theme.alpha(Theme.text, 0.1)
        }
        Column {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.leftMargin: 16
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            spacing: 0
            Label {
                width: parent.width
                text: tile.value
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                text: tile.label
                color: Theme.textMuted
                font.pixelSize: 12
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                visible: tile.sub.length > 0
                text: tile.sub
                color: Theme.textDim
                font.pixelSize: 11
                elide: Text.ElideRight
            }
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight + (root.app ? root.app.barSpace : 12)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        WheelScroll { view: flick }

        ColumnLayout {
            id: column
            x: 0
            width: flick.width - 12
            spacing: 12

            // ---- title and the year to look at ------------------------------------------
            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("Your year in music")
                        color: Theme.text
                        font.pixelSize: root.phone ? 20 : 24
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: qsTr("What you listened to in %1").arg(root.shownYear)
                        color: Theme.textMuted
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                }
                IconButton {
                    objectName: "yearOlder"
                    icon: "chevronLeft"
                    enabled: root.hasOlder
                    onClicked: root.older()
                }
                Label {
                    objectName: "yearLabel"
                    text: root.shownYear
                    color: Theme.text
                    font.pixelSize: 20
                    font.weight: Font.DemiBold
                }
                IconButton {
                    objectName: "yearNewer"
                    icon: "chevronRight"
                    enabled: root.hasNewer
                    onClicked: root.newer()
                }
            }

            // ---- nothing to look back on --------------------------------------------------
            EmptyState {
                objectName: "yearEmpty"
                visible: !root.hasPlays
                Layout.fillWidth: true
                Layout.topMargin: 40
                icon: "calendar"
                title: qsTr("Nothing to look back on yet")
                subtitle: root.years.length > 0 ? qsTr("You did not listen to anything in %1.").arg(root.shownYear)
                                                : qsTr("Play some songs and this page fills with your listening, year by year.")
            }

            // ---- how long -----------------------------------------------------------------
            Rectangle {
                id: hero
                objectName: "yearHero"
                visible: root.hasPlays
                Layout.fillWidth: true
                implicitHeight: heroCol.implicitHeight + 40
                radius: Theme.radiusM
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: Theme.primaryContainer }
                    GradientStop { position: 1.0; color: Theme.alpha(Theme.tertiary, 0.45) }
                }

                Column {
                    id: heroCol
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.leftMargin: 22
                    anchors.rightMargin: 22
                    spacing: 2
                    Label {
                        text: qsTr("In %1 you listened for").arg(root.shownYear)
                        color: Theme.text
                        font.pixelSize: 14
                    }
                    Row {
                        spacing: 8
                        Repeater {
                            model: root.durationParts(root.info.listeningMs || 0)
                            delegate: Row {
                                required property var modelData
                                spacing: 3
                                Label {
                                    objectName: "yearHeroValue"
                                    text: modelData.value
                                    color: Theme.text
                                    font.pixelSize: root.phone ? 40 : 52
                                    font.weight: Font.Bold
                                }
                                Label {
                                    anchors.baseline: parent.children[0].baseline
                                    text: modelData.unit
                                    color: Theme.textDim
                                    font.pixelSize: 18
                                }
                            }
                        }
                    }
                    Label {
                        width: parent.width
                        wrapMode: Text.WordWrap
                        text: qsTr("%1 plays of %2 different songs by %3 artists")
                              .arg(root.info.plays || 0).arg(root.info.songs || 0).arg(root.info.artists || 0)
                        color: Theme.text
                        font.pixelSize: 14
                    }
                }
            }

            // ---- highlights -----------------------------------------------------------------
            Flow {
                id: tiles
                visible: root.hasPlays
                Layout.fillWidth: true
                spacing: 12
                readonly property int columns: column.width >= 900 ? 4 : column.width >= 560 ? 3 : 2
                readonly property real cellW: Math.floor((column.width - (columns - 1) * spacing) / columns)

                Tile {
                    objectName: "yearTile_discoveries"
                    width: tiles.cellW
                    icon: "note"
                    value: root.info.discoveries || 0
                    label: qsTr("New songs discovered")
                    sub: qsTr("heard for the first time")
                }
                Tile {
                    objectName: "yearTile_streak"
                    width: tiles.cellW
                    icon: "refresh"
                    value: root.info.longestStreak || 0
                    label: root.plural(root.info.longestStreak || 0, qsTr("day in a row"), qsTr("days in a row"))
                    sub: qsTr("%1 days with music").arg(root.info.activeDays || 0)
                }
                Tile {
                    objectName: "yearTile_busiestDay"
                    width: tiles.cellW
                    icon: "calendar"
                    value: root.dateText((root.info.busiestDay || {}).date)
                    label: qsTr("Busiest day")
                    sub: qsTr("%n play(s)", "", (root.info.busiestDay || {}).plays || 0)
                }
                Tile {
                    objectName: "yearTile_peakHour"
                    width: tiles.cellW
                    icon: "clock"
                    value: root.peakHour()
                    label: qsTr("Favourite hour")
                    sub: qsTr("when you listened most")
                }
                Tile {
                    objectName: "yearTile_topMonth"
                    width: tiles.cellW
                    visible: (root.info.topMonth ?? -1) >= 0
                    icon: "calendar"
                    value: (root.info.topMonth ?? -1) >= 0 ? root.monthNames[root.info.topMonth] : ""
                    label: qsTr("Busiest month")
                    sub: qsTr("%n play(s)", "", (root.info.months || [])[root.info.topMonth] || 0)
                }
                Tile {
                    objectName: "yearTile_genre"
                    width: tiles.cellW
                    visible: !!(root.info.topGenre || {}).name
                    icon: "tune"
                    value: (root.info.topGenre || {}).name || ""
                    label: qsTr("Top genre")
                    sub: qsTr("%n play(s)", "", (root.info.topGenre || {}).plays || 0)
                }
                Tile {
                    objectName: "yearTile_first"
                    width: tiles.columns >= 3 ? tiles.cellW * 2 + tiles.spacing : tiles.cellW * tiles.columns + (tiles.columns - 1) * tiles.spacing
                    visible: !!(root.info.firstSong || {}).title
                    icon: "play"
                    value: (root.info.firstSong || {}).title || ""
                    label: qsTr("The first song of the year")
                    sub: root.dateText((root.info.firstSong || {}).date) + " · " + ((root.info.firstSong || {}).subtitle || "")
                }
            }

            // ---- month by month ---------------------------------------------------------------
            Rectangle {
                id: monthCard
                objectName: "yearMonths"
                visible: root.hasPlays
                Layout.fillWidth: true
                implicitHeight: 210
                radius: Theme.radiusM
                color: Theme.surface
                border.width: 1
                border.color: Theme.alpha(Theme.outline, 0.7)

                readonly property var counts: root.info.months || []
                readonly property real peak: Math.max(1, ...counts)
                readonly property real chartH: 120

                Label {
                    x: 16
                    y: 14
                    text: qsTr("Month by month")
                    color: Theme.text
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
                Row {
                    id: bars
                    x: 16
                    y: 48
                    width: parent.width - 32
                    height: monthCard.chartH + 36
                    spacing: 6
                    Repeater {
                        model: 12
                        delegate: Item {
                            id: bar
                            required property int index
                            readonly property int count: monthCard.counts[index] || 0
                            readonly property bool peak: index === root.info.topMonth
                            width: (bars.width - 11 * bars.spacing) / 12
                            height: bars.height
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: fill.top
                                anchors.bottomMargin: 2
                                visible: bar.peak
                                text: bar.count
                                color: Theme.text
                                font.pixelSize: 11
                            }
                            Rectangle {
                                id: fill
                                objectName: "yearBar_" + bar.index
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: 18
                                width: Math.min(parent.width, 28)
                                height: bar.count > 0 ? Math.max(4, bar.count / monthCard.peak * monthCard.chartH) : 2
                                radius: 4
                                color: bar.peak ? Theme.primary : bar.count > 0 ? Theme.alpha(Theme.primary, 0.45) : Theme.alpha(Theme.text, 0.1)
                            }
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                text: root.monthNames[bar.index].substring(0, root.phone ? 1 : 3)
                                color: bar.peak ? Theme.text : Theme.textMuted
                                font.pixelSize: 11
                            }
                        }
                    }
                }
            }

            // ---- the most played of the year -----------------------------------------------------
            Flow {
                id: tops
                visible: root.hasPlays
                Layout.fillWidth: true
                spacing: 12
                readonly property int columns: column.width >= 1000 ? 3 : column.width >= 660 ? 2 : 1
                readonly property real cardW: Math.floor((column.width - (columns - 1) * spacing) / columns)

                TopCard {
                    objectName: "yearTop_songs"
                    width: tops.cardW
                    heading: qsTr("Songs of the year")
                    icon: "note"
                    kind: "songs"
                    shown: 5
                    showViewAll: false
                    rows: root.info.topSongs || []
                    onRowClicked: (i) => player.playIds(rows.map(r => Number(r.key)), i)
                }
                TopCard {
                    objectName: "yearTop_artists"
                    width: tops.cardW
                    heading: qsTr("Artists of the year")
                    icon: "person"
                    kind: "artists"
                    shown: 5
                    showViewAll: false
                    rows: root.info.topArtists || []
                    onRowClicked: (i) => root.app.showArtist(rows[i].key)
                }
                TopCard {
                    objectName: "yearTop_albums"
                    width: tops.cardW
                    heading: qsTr("Albums of the year")
                    icon: "album"
                    kind: "albums"
                    shown: 5
                    showViewAll: false
                    rows: root.info.topAlbums || []
                    onRowClicked: (i) => root.app.showAlbum(rows[i].key)
                }
            }
        }
    }
}

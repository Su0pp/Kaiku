import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Your year in music: how long you listened, what you played most, when, and a few highlights.
// Built from the listens of one calendar year (library.yearInReview).
Item {
    id: root

    property var app
    property int year: 0                // 0 = the newest year with listens
    property int month: 0               // 1..12 = only that month of the year, 0 = all of it
    property int day: 0                 // 1..31 = only that day of the month, 0 = all of it
    property var info: ({})
    readonly property alias flick: flick
    readonly property var years: info.years || []
    readonly property bool hasPlays: (info.plays || 0) > 0
    readonly property bool phone: !!app && app.compact

    function refresh() {
        info = Library.yearInReview(year, month, day)
    }
    Connections {
        target: Library
        function onStatsChanged() { if (root.visible) root.refresh() }
    }
    onVisibleChanged: if (visible) refresh()
    onYearChanged: { month = 0; refresh() }
    onMonthChanged: { day = 0; refresh() }
    onDayChanged: refresh()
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
    readonly property var longMonths: [qsTr("January"), qsTr("February"), qsTr("March"), qsTr("April"), qsTr("May"), qsTr("June"),
                                       qsTr("July"), qsTr("August"), qsTr("September"), qsTr("October"), qsTr("November"), qsTr("December")]
    readonly property bool monthly: (info.month || 0) > 0
    readonly property bool daily: (info.day || 0) > 0
    readonly property string shownPeriod: daily ? info.day + " " + longMonths[info.month - 1] + " " + shownYear : monthly ? longMonths[info.month - 1] + " " + shownYear : String(shownYear)
    // the months of this year with listens, for stepping from one to the next
    function monthBeside(step) {
        const counts = info.months || []
        for (let m = month + step; m >= 1 && m <= 12; m += step)
            if (counts[m - 1] > 0) return m
        return 0
    }
    // the same for the days of the month
    function dayBeside(step) {
        const counts = info.days || []
        for (let d = day + step; d >= 1 && d <= counts.length; d += step)
            if (counts[d - 1] > 0) return d
        return 0
    }
    // one period back (-1) or on (1), and whether there is one
    function hasBeside(step) {
        return daily ? dayBeside(step) > 0 : monthly ? monthBeside(step) > 0 : step < 0 ? hasOlder : hasNewer
    }
    function go(step) {
        if (!hasBeside(step)) return
        if (daily) day = dayBeside(step)
        else if (monthly) month = monthBeside(step)
        else if (step < 0) older()
        else newer()
    }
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
    function playsText(n) { return n === 1 ? qsTr("1 play") : qsTr("%1 plays").arg(n) }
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
                font.weight: Font.Medium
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
                        // next to the "whole year" button a phone has room for one word
                        text: root.daily ? (root.phone ? qsTr("Day") : qsTr("Your day in music"))
                              : root.monthly ? (root.phone ? qsTr("Month") : qsTr("Your month in music")) : qsTr("Your year in music")
                        color: Theme.text
                        font.pixelSize: root.phone ? 20 : 24
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: !(root.phone && root.monthly)
                        text: (root.daily ? qsTr("What you listened to on %1") : qsTr("What you listened to in %1")).arg(root.shownPeriod)
                        color: Theme.textMuted
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                }
                PillButton {
                    objectName: "yearWhole"
                    visible: root.monthly
                    implicitHeight: 40
                    filled: false
                    icon: "calendar"
                    text: root.phone ? "" : root.daily ? qsTr("Whole month") : qsTr("Whole year")
                    onClicked: root.daily ? root.day = 0 : root.month = 0
                }
                IconButton {
                    objectName: "yearShare"
                    enabled: root.hasPlays // (always there: a button that appears while the page is hidden is not laid out, Qt 6.4)
                    icon: "share"
                    onClicked: root.app.shareYear(root.info, root.shownPeriod)
                }
                IconButton {
                    objectName: "yearOlder"
                    icon: "chevronLeft"
                    enabled: root.hasBeside(-1)
                    onClicked: root.go(-1)
                }
                Label {
                    objectName: "yearLabel"
                    text: (root.daily ? root.info.day + " " : "") + (root.monthly ? root.monthNames[root.info.month - 1] + " " + root.shownYear : root.shownYear)
                    color: Theme.text
                    font.pixelSize: 20
                    font.weight: Font.Medium
                }
                IconButton {
                    objectName: "yearNewer"
                    icon: "chevronRight"
                    enabled: root.hasBeside(1)
                    onClicked: root.go(1)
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
                        text: (root.daily ? qsTr("On %1 you listened for") : qsTr("In %1 you listened for")).arg(root.shownPeriod)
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
                        text: qsTr("%1 of %2 by %3").arg(root.playsText(root.info.plays || 0))
                              .arg(root.info.songs === 1 ? qsTr("one song") : qsTr("%1 different songs").arg(root.info.songs || 0))
                              .arg(root.info.artists === 1 ? qsTr("one artist") : qsTr("%1 artists").arg(root.info.artists || 0))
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
                    visible: !root.daily
                    width: tiles.cellW
                    icon: "refresh"
                    value: root.info.longestStreak || 0
                    label: root.plural(root.info.longestStreak || 0, qsTr("day in a row"), qsTr("days in a row"))
                    sub: root.info.activeDays === 1 ? qsTr("1 day with music") : qsTr("%1 days with music").arg(root.info.activeDays || 0)
                }
                Tile {
                    objectName: "yearTile_busiestDay"
                    visible: !root.daily
                    width: tiles.cellW
                    icon: "calendar"
                    value: root.dateText((root.info.busiestDay || {}).date)
                    label: qsTr("Busiest day")
                    sub: root.playsText((root.info.busiestDay || {}).plays || 0)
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
                    visible: !root.monthly && (root.info.topMonth ?? -1) >= 0
                    icon: "calendar"
                    value: (root.info.topMonth ?? -1) >= 0 ? root.monthNames[root.info.topMonth] : ""
                    label: qsTr("Busiest month")
                    sub: root.playsText((root.info.months || [])[root.info.topMonth] || 0)
                }
                Tile {
                    objectName: "yearTile_genre"
                    width: tiles.cellW
                    visible: !!(root.info.topGenre || {}).name
                    icon: "tune"
                    value: (root.info.topGenre || {}).name || ""
                    label: qsTr("Top genre")
                    sub: root.playsText((root.info.topGenre || {}).plays || 0)
                }
                Tile {
                    objectName: "yearTile_first"
                    width: tiles.columns >= 3 ? tiles.cellW * 2 + tiles.spacing : tiles.cellW * tiles.columns + (tiles.columns - 1) * tiles.spacing
                    visible: !!(root.info.firstSong || {}).title
                    icon: "play"
                    value: (root.info.firstSong || {}).title || ""
                    label: root.daily ? qsTr("The first song of the day") : root.monthly ? qsTr("The first song of the month") : qsTr("The first song of the year")
                    sub: (root.daily ? (root.info.firstSong || {}).time : root.dateText((root.info.firstSong || {}).date)) + " · " + ((root.info.firstSong || {}).subtitle || "")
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
                    id: monthTitle
                    text: qsTr("Month by month")
                    color: Theme.text
                    font.pixelSize: 16
                    font.weight: Font.Medium
                }
                Label {
                    anchors.right: parent.right
                    anchors.rightMargin: 16
                    anchors.baseline: monthTitle.baseline
                    text: root.monthly ? (root.phone ? qsTr("Tap it again for the whole year") : qsTr("Click it again for the whole year"))
                                       : (root.phone ? qsTr("Tap a month for its own page") : qsTr("Click a month for its own page"))
                    visible: monthTitle.width + implicitWidth + 48 < parent.width
                    color: Theme.textMuted
                    font.pixelSize: 12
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
                            readonly property bool chosen: root.info.month === index + 1
                            readonly property bool lit: root.monthly ? chosen : peak
                            width: (bars.width - 11 * bars.spacing) / 12
                            height: bars.height
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: fill.top
                                anchors.bottomMargin: 2
                                visible: bar.lit || (barArea.containsMouse && bar.count > 0)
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
                                color: bar.lit ? Theme.primary : barArea.containsMouse && bar.count > 0 ? Theme.alpha(Theme.primary, 0.7) : bar.count > 0 ? Theme.alpha(Theme.primary, 0.45) : Theme.alpha(Theme.text, 0.1)
                            }
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                text: root.monthNames[bar.index].substring(0, root.phone ? 1 : 3)
                                color: bar.lit ? Theme.text : Theme.textMuted
                                font.pixelSize: 11
                            }
                            // the month on its own; once more for the whole year again
                            MouseArea {
                                id: barArea
                                objectName: "yearBarArea_" + bar.index
                                anchors.fill: parent
                                enabled: bar.count > 0
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.month = bar.chosen ? 0 : bar.index + 1
                            }
                        }
                    }
                }
            }

            // ---- a month's days -----------------------------------------------------------------
            Rectangle {
                id: dayCard
                objectName: "yearDays"
                visible: root.hasPlays && root.monthly
                Layout.fillWidth: true
                implicitHeight: 190
                radius: Theme.radiusM
                color: Theme.surface
                border.width: 1
                border.color: Theme.alpha(Theme.outline, 0.7)

                readonly property var counts: root.info.days || []
                readonly property real peak: Math.max(1, ...counts)

                Label {
                    id: dayTitle
                    x: 16
                    y: 14
                    text: qsTr("Day by day")
                    color: Theme.text
                    font.pixelSize: 16
                    font.weight: Font.Medium
                }
                Label {
                    anchors.right: parent.right
                    anchors.rightMargin: 16
                    anchors.baseline: dayTitle.baseline
                    text: root.daily ? (root.phone ? qsTr("Tap it again for the whole month") : qsTr("Click it again for the whole month"))
                                     : (root.phone ? qsTr("Tap a day for its own page") : qsTr("Click a day for its own page"))
                    visible: dayTitle.width + implicitWidth + 48 < parent.width
                    color: Theme.textMuted
                    font.pixelSize: 12
                }
                Row {
                    id: dayBars
                    x: 16
                    y: 48
                    width: parent.width - 32
                    height: 128
                    spacing: root.phone ? 2 : 4
                    Repeater {
                        model: dayCard.counts.length
                        delegate: Item {
                            id: dayBar
                            required property int index
                            readonly property int count: dayCard.counts[index] || 0
                            readonly property bool chosen: root.info.day === index + 1
                            readonly property bool lit: root.daily ? chosen : count > 0 && count === dayCard.peak
                            objectName: "yearDay_" + (index + 1)
                            width: (dayBars.width - (dayCard.counts.length - 1) * dayBars.spacing) / Math.max(1, dayCard.counts.length)
                            height: dayBars.height
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: dayFill.top
                                visible: dayBar.count > 0 && (dayArea.containsMouse || dayBar.lit)
                                text: dayBar.count
                                color: Theme.text
                                font.pixelSize: 11
                            }
                            Rectangle {
                                id: dayFill
                                anchors.bottom: parent.bottom
                                anchors.bottomMargin: 18
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: Math.min(parent.width, 22)
                                height: dayBar.count > 0 ? Math.max(4, dayBar.count / dayCard.peak * 92) : 2
                                radius: Math.min(4, width / 2)
                                color: dayBar.lit ? Theme.primary : dayArea.containsMouse && dayBar.count > 0 ? Theme.alpha(Theme.primary, 0.7)
                                       : dayBar.count > 0 ? Theme.alpha(Theme.primary, 0.45) : Theme.alpha(Theme.text, 0.1)
                            }
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                anchors.bottom: parent.bottom
                                visible: dayBar.chosen || (!root.daily || Math.abs(dayBar.index + 1 - root.info.day) > 1) && dayBar.index % 5 === 0 || (dayBar.index === dayCard.counts.length - 1 && dayBar.index % 5 > 2)
                                text: dayBar.index + 1
                                color: dayBar.chosen ? Theme.text : Theme.textMuted
                                font.pixelSize: 11
                            }
                            // the day on its own; once more for the whole month again
                            MouseArea {
                                id: dayArea
                                anchors.fill: parent
                                anchors.margins: -dayBars.spacing / 2 // no gaps between narrow bars
                                enabled: dayBar.count > 0
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.day = dayBar.chosen ? 0 : dayBar.index + 1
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
                    heading: root.daily ? qsTr("Songs of the day") : root.monthly ? qsTr("Songs of the month") : qsTr("Songs of the year")
                    icon: "note"
                    kind: "songs"
                    shown: 5
                    showViewAll: false
                    rows: root.info.topSongs || []
                    onRowClicked: (i) => Player.playIds(rows.map(r => Number(r.key)), i)
                }
                TopCard {
                    objectName: "yearTop_artists"
                    width: tops.cardW
                    heading: root.daily ? qsTr("Artists of the day") : root.monthly ? qsTr("Artists of the month") : qsTr("Artists of the year")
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
                    heading: root.daily ? qsTr("Albums of the day") : root.monthly ? qsTr("Albums of the month") : qsTr("Albums of the year")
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

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Shapes
import Kaiku.Native

// Listening statistics: library totals, when you listen, which formats you have,
// and the most played songs, albums and artists.
Item {
    id: root

    property var app
    property var info: ({})
    property var songs: []
    property var albums: []
    property var artists: []
    readonly property alias flick: flick
    readonly property bool hasPlays: (info.totalPlays || 0) > 0

    function refresh() {
        info = Library.stats()
        songs = Library.topSongs(10)
        albums = Library.topAlbums(10)
        artists = Library.topArtists(10)
    }
    Connections {
        target: Library
        function onStatsChanged() { if (root.visible) root.refresh() }
    }
    onVisibleChanged: if (visible) refresh()
    Component.onCompleted: refresh()

    // --- formatting --------------------------------------------------------------
    function durationParts(ms) {
        const minutes = Math.round(ms / 60000)
        const h = Math.floor(minutes / 60)
        const m = minutes % 60
        return h > 0 ? [{value: h, unit: "h"}, {value: m, unit: "m"}] : [{value: m, unit: "m"}]
    }
    function sizeParts(bytes) {
        const units = ["B", "KB", "MB", "GB", "TB"]
        let v = bytes
        let i = 0
        while (v >= 1000 && i < units.length - 1) { v /= 1000; ++i }
        return [{value: i >= 3 ? v.toFixed(1) : Math.round(v), unit: units[i]}]
    }
    function hourLabel(h) { return (h < 10 ? "0" : "") + h + ":00" }

    // distinct, readable on the dark cards
    readonly property var formatColors: ["#7aa2f7", "#9ece6a", "#ff9e64", "#bb9af7", "#7dcfff", "#e0af68"]
    readonly property color otherColor: "#a9b1d6"

    // formats with their colour, share and arc on the donut; the smallest ones are grouped as "Other"
    readonly property var formats: {
        const src = info.formats || []
        const total = info.songs || 0
        const list = []
        let otherCount = 0
        const others = []
        for (let i = 0; i < src.length; ++i) {
            if (i < formatColors.length)
                list.push({name: src[i].name, key: src[i].name, count: src[i].count, color: formatColors[i]})
            else {
                otherCount += src[i].count
                others.push(src[i].name)
            }
        }
        if (otherCount > 0)
            list.push({name: qsTr("Other"), key: others.join("|"), count: otherCount, color: otherColor})
        // arcs: proportional, but never so thin that a format cannot be seen
        const gap = list.length > 1 ? 4 : 0
        const room = 360 - gap * list.length
        const minSweep = 5
        let big = 0
        let small = 0
        for (const f of list) {
            const s = total > 0 ? f.count / total * room : 0
            if (s < minSweep) small += minSweep - s; else big += s
        }
        let angle = -90
        for (const f of list) {
            f.percent = total > 0 ? f.count / total * 100 : 0
            let s = total > 0 ? f.count / total * room : 0
            s = s < minSweep ? minSweep : s * (big - small) / big
            f.start = angle + gap / 2
            f.sweep = Math.max(0.1, s)
            angle += s + gap
        }
        return list
    }

    // --- layout ------------------------------------------------------------------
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
            // leave room for the scroll bar
            x: 0
            width: flick.width - 12
            spacing: 12

            // ---- totals ---------------------------------------------------------
            Flow {
                id: tiles
                Layout.fillWidth: true
                spacing: 12
                readonly property int columns: column.width >= 880 ? 6 : column.width >= 560 ? 3 : 2
                readonly property real cellW: Math.floor((column.width - (columns - 1) * spacing) / columns)

                Repeater {
                    model: [
                        {id: "songs", label: qsTr("Songs"), icon: "note", parts: [{value: root.info.songs || 0, unit: ""}]},
                        {id: "albums", label: qsTr("Albums"), icon: "album", parts: [{value: root.info.albums || 0, unit: ""}]},
                        {id: "singles", label: qsTr("Singles"), icon: "note", parts: [{value: root.info.singles || 0, unit: ""}]},
                        {id: "artists", label: qsTr("Artists"), icon: "person", parts: [{value: root.info.artists || 0, unit: ""}]},
                        {id: "duration", label: qsTr("Total duration"), icon: "clock", parts: root.durationParts(root.info.durationMs || 0)},
                        {id: "size", label: qsTr("Total size"), icon: "storage", parts: root.sizeParts(root.info.sizeBytes || 0)}
                    ]

                    delegate: Rectangle {
                        id: tile
                        required property var modelData
                        objectName: "statsTile_" + modelData.id
                        width: tiles.cellW
                        implicitHeight: 76
                        height: implicitHeight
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
                            name: tile.modelData.icon
                            size: 58
                            color: Theme.alpha(Theme.text, 0.1)
                        }
                        Column {
                            anchors.left: parent.left
                            anchors.leftMargin: 16
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 0
                            Row {
                                spacing: 2
                                Repeater {
                                    model: tile.modelData.parts
                                    delegate: Row {
                                        required property var modelData
                                        spacing: 1
                                        Label {
                                            text: modelData.value
                                            color: Theme.text
                                            font.pixelSize: 28
                                            font.weight: Font.Medium
                                        }
                                        Label {
                                            anchors.baseline: parent.children[0].baseline
                                            text: modelData.unit
                                            color: Theme.textMuted
                                            font.pixelSize: 13
                                        }
                                    }
                                }
                            }
                            Label {
                                text: tile.modelData.label
                                color: Theme.textMuted
                                font.pixelSize: 12
                            }
                        }
                    }
                }
            }

            // ---- activity, hours, formats --------------------------------------------
            // three cards side by side, or two and one, or stacked
            Item {
                id: middle
                Layout.fillWidth: true
                readonly property real spacing: 12
                readonly property real cardH: 226
                readonly property int columns: column.width >= 1000 ? 3 : column.width >= 640 ? 2 : 1
                readonly property real side: 330
                readonly property real half: Math.floor((column.width - spacing) / 2)
                implicitHeight: columns === 3 ? cardH : columns === 2 ? 2 * cardH + spacing : 3 * cardH + 2 * spacing

                // listening activity: one cell per day, a week per column
                Rectangle {
                    id: activityCard
                    objectName: "activityCard"
                    x: 0
                    y: 0
                    width: middle.columns === 3 ? middle.side : middle.columns === 2 ? middle.half : column.width
                    height: middle.cardH
                    radius: Theme.radiusM
                    color: Theme.surface
                    border.width: 1
                    border.color: Theme.alpha(Theme.outline, 0.7)

                    property string hovered: ""
                    readonly property var days: root.info.activity || []
                    readonly property int startDow: days.length > 0 ? days[0].dow : 0
                    readonly property int weeks: Math.ceil((startDow + days.length) / 7)
                    readonly property int maxCount: {
                        let m = 0
                        for (const d of days) m = Math.max(m, d.count)
                        return m
                    }
                    readonly property real labelW: 30
                    readonly property real gridW: width - 32 - labelW
                    readonly property real pitch: Math.max(8, Math.min(16, gridW / Math.max(1, weeks)))
                    readonly property real cell: pitch - 3
                    readonly property var monthNames: [qsTr("Jan"), qsTr("Feb"), qsTr("Mar"), qsTr("Apr"), qsTr("May"), qsTr("Jun"),
                                                       qsTr("Jul"), qsTr("Aug"), qsTr("Sep"), qsTr("Oct"), qsTr("Nov"), qsTr("Dec")]
                    // where the month names go: the column that starts a new month, but not so close to the
                    // next one that they would overlap
                    readonly property var monthLabels: {
                        const marks = []
                        let last = -1
                        for (let c = 0; c < weeks; ++c) {
                            const i = Math.max(0, c * 7 - startDow)
                            if (i >= days.length) break
                            const m = days[i].month
                            if (m !== last) {
                                marks.push({col: c, month: m})
                                last = m
                            }
                        }
                        if (marks.length > 1 && marks[1].col - marks[0].col < 3)
                            marks.shift()
                        return marks
                    }
                    function level(count) {
                        if (count <= 0 || maxCount <= 0) return 0
                        return Math.max(1, Math.ceil(count / maxCount * 4))
                    }
                    function levelColor(l) {
                        return l === 0 ? Theme.cardHigh : Theme.alpha(Theme.primary, [0, 0.3, 0.5, 0.75, 1][l])
                    }

                    Label {
                        x: 16; y: 14
                        text: qsTr("Listening activity")
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.Medium
                    }
                    Label {
                        anchors.right: parent.right
                        anchors.rightMargin: 16
                        y: 18
                        text: activityCard.hovered.length > 0 ? activityCard.hovered : qsTr("Last 90 days")
                        color: Theme.textMuted
                        font.pixelSize: 12
                    }

                    Item {
                        id: heat
                        x: 16
                        y: 52
                        width: parent.width - 32
                        height: 7 * activityCard.pitch + 18

                        // month names above the first week of each month
                        Repeater {
                            model: activityCard.monthLabels
                            delegate: Label {
                                required property var modelData
                                x: activityCard.labelW + modelData.col * activityCard.pitch
                                y: 0
                                text: activityCard.monthNames[modelData.month - 1]
                                color: Theme.textMuted
                                font.pixelSize: 11
                            }
                        }
                        Repeater {
                            model: [{row: 0, name: qsTr("Mon")}, {row: 2, name: qsTr("Wed")}, {row: 4, name: qsTr("Fri")}]
                            delegate: Label {
                                required property var modelData
                                y: 18 + modelData.row * activityCard.pitch + (activityCard.cell - implicitHeight) / 2
                                text: modelData.name
                                color: Theme.textMuted
                                font.pixelSize: 11
                            }
                        }
                        Repeater {
                            model: activityCard.days.length
                            delegate: Rectangle {
                                required property int index
                                readonly property var d: activityCard.days[index]
                                objectName: "activityCell"
                                x: activityCard.labelW + Math.floor((activityCard.startDow + index) / 7) * activityCard.pitch
                                y: 18 + ((activityCard.startDow + index) % 7) * activityCard.pitch
                                width: activityCard.cell
                                height: activityCard.cell
                                radius: 3
                                color: activityCard.levelColor(activityCard.level(d.count))
                                MouseArea {
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onEntered: activityCard.hovered = activityCard.monthNames[d.month - 1] + " " + d.day + " · "
                                               + (d.count === 1 ? qsTr("1 play") : qsTr("%1 plays").arg(d.count))
                                    onExited: activityCard.hovered = ""
                                }
                            }
                        }
                    }

                    Row {
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 12
                        spacing: 6
                        Label { text: qsTr("Less"); color: Theme.textMuted; font.pixelSize: 11; anchors.verticalCenter: parent.verticalCenter }
                        Repeater {
                            model: 5
                            delegate: Rectangle {
                                required property int index
                                width: 12; height: 12; radius: 3
                                color: activityCard.levelColor(index)
                            }
                        }
                        Label { text: qsTr("More"); color: Theme.textMuted; font.pixelSize: 11; anchors.verticalCenter: parent.verticalCenter }
                    }
                }

                // listening hours: plays by hour of the day
                Rectangle {
                    id: hoursCard
                    objectName: "hoursCard"
                    x: middle.columns === 3 ? middle.side + middle.spacing : 0
                    y: middle.columns === 3 ? 0 : middle.columns === 2 ? middle.cardH + middle.spacing : middle.cardH + middle.spacing
                    width: middle.columns === 3 ? column.width - 2 * middle.side - 2 * middle.spacing : column.width
                    height: middle.cardH
                    radius: Theme.radiusM
                    color: Theme.surface
                    border.width: 1
                    border.color: Theme.alpha(Theme.outline, 0.7)

                    readonly property var hours: root.info.hours || []
                    readonly property int maxCount: {
                        let m = 0
                        for (const h of hours) m = Math.max(m, h)
                        return m
                    }
                    readonly property int peak: hours.indexOf(maxCount)
                    property int hover: -1
                    readonly property int marked: hover >= 0 ? hover : peak
                    readonly property real plotX: 16
                    readonly property real plotW: width - 32
                    readonly property real plotY: 84
                    readonly property real plotH: 90

                    function px(h) { return (h + 0.5) / 24 * plotW }
                    function py(v) { return maxCount > 0 ? plotH - v / maxCount * (plotH - 10) : plotH }
                    // a smooth line through the hours (Catmull-Rom as Béziers)
                    readonly property string linePath: {
                        if (hours.length !== 24)
                            return ""
                        const pts = [{x: 0, y: py(hours[0])}]
                        for (let h = 0; h < 24; ++h)
                            pts.push({x: px(h), y: py(hours[h])})
                        pts.push({x: plotW, y: py(hours[23])})
                        let d = "M " + pts[0].x + " " + pts[0].y
                        for (let i = 0; i < pts.length - 1; ++i) {
                            const p0 = pts[Math.max(0, i - 1)], p1 = pts[i], p2 = pts[i + 1], p3 = pts[Math.min(pts.length - 1, i + 2)]
                            const c1x = p1.x + (p2.x - p0.x) / 6, c2x = p2.x - (p3.x - p1.x) / 6
                            const c1y = Math.min(plotH, Math.max(0, p1.y + (p2.y - p0.y) / 6))
                            const c2y = Math.min(plotH, Math.max(0, p2.y - (p3.y - p1.y) / 6))
                            d += " C " + c1x + " " + c1y + " " + c2x + " " + c2y + " " + p2.x + " " + p2.y
                        }
                        return d
                    }

                    Label {
                        x: 16; y: 14
                        text: qsTr("Listening hours")
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.Medium
                    }

                    Item {
                        id: plot
                        x: hoursCard.plotX
                        y: hoursCard.plotY
                        width: hoursCard.plotW
                        height: hoursCard.plotH

                        Shape {
                            anchors.fill: parent
                            layer.enabled: true
                            layer.samples: 4
                            visible: hoursCard.linePath.length > 0
                            ShapePath {
                                strokeWidth: 0
                                strokeColor: "transparent"
                                fillGradient: LinearGradient {
                                    y1: 0
                                    y2: hoursCard.plotH
                                    GradientStop { position: 0; color: Theme.alpha(Theme.primary, 0.45) }
                                    GradientStop { position: 1; color: Theme.alpha(Theme.primary, 0.02) }
                                }
                                PathSvg { path: hoursCard.linePath + " L " + hoursCard.plotW + " " + hoursCard.plotH + " L 0 " + hoursCard.plotH + " Z" }
                            }
                            ShapePath {
                                strokeWidth: 2
                                strokeColor: Theme.primary
                                fillColor: "transparent"
                                capStyle: ShapePath.RoundCap
                                PathSvg { path: hoursCard.linePath }
                            }
                        }

                        // the marked hour (the peak, or the one under the mouse)
                        Rectangle {
                            visible: hoursCard.maxCount > 0
                            x: hoursCard.px(hoursCard.marked) - 0.5
                            width: 1
                            y: hoursCard.py(hoursCard.hours[hoursCard.marked] || 0)
                            height: parent.height - y
                            color: Theme.alpha(Theme.primary, 0.5)
                        }
                        Rectangle {
                            visible: hoursCard.maxCount > 0
                            width: 9; height: 9; radius: 5
                            x: hoursCard.px(hoursCard.marked) - 4.5
                            y: hoursCard.py(hoursCard.hours[hoursCard.marked] || 0) - 4.5
                            color: Theme.primary
                            border.width: 2
                            border.color: Theme.surface
                        }
                        Rectangle {
                            id: bubble
                            objectName: "hoursBubble"
                            visible: hoursCard.maxCount > 0
                            width: bubbleCol.implicitWidth + 20
                            height: bubbleCol.implicitHeight + 10
                            radius: 10
                            color: Theme.text
                            x: Math.max(0, Math.min(plot.width - width, hoursCard.px(hoursCard.marked) - width / 2))
                            y: Math.max(-40, hoursCard.py(hoursCard.hours[hoursCard.marked] || 0) - height - 10)
                            Column {
                                id: bubbleCol
                                anchors.centerIn: parent
                                Label {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    text: hoursCard.hover >= 0 ? qsTr("%1 plays").arg(hoursCard.hours[hoursCard.hover]) : qsTr("Most played")
                                    color: Theme.bg
                                    font.pixelSize: 10
                                }
                                Label {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    objectName: "hoursBubbleHour"
                                    text: root.hourLabel(hoursCard.marked)
                                    color: Theme.bg
                                    font.pixelSize: 14
                                    font.weight: Font.Medium
                                }
                            }
                        }

                        HoverHandler {
                            id: hoursHover
                            onPointChanged: {
                                if (hovered)
                                    hoursCard.hover = Math.max(0, Math.min(23, Math.floor(point.position.x / plot.width * 24)))
                            }
                            onHoveredChanged: if (!hovered) hoursCard.hover = -1
                        }
                    }

                    Repeater {
                        model: [0, 6, 12, 18, 24]
                        delegate: Label {
                            required property int modelData
                            x: hoursCard.plotX + modelData / 24 * hoursCard.plotW - (modelData === 24 ? implicitWidth : modelData === 0 ? 0 : implicitWidth / 2)
                            y: hoursCard.plotY + hoursCard.plotH + 6
                            text: (modelData < 10 ? "0" : "") + modelData
                            color: Theme.textMuted
                            font.pixelSize: 11
                        }
                    }
                    Label {
                        objectName: "hoursCaption"
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 12
                        text: hoursCard.maxCount > 0
                              ? qsTr("You listen most often at %1, with %2 plays in that hour.").arg(root.hourLabel(hoursCard.peak)).arg(hoursCard.maxCount)
                              : qsTr("Play some music and your listening hours show up here.")
                        color: Theme.textMuted
                        font.pixelSize: 12
                    }
                }

                // audio formats
                Rectangle {
                    id: formatsCard
                    objectName: "formatsCard"
                    x: middle.columns === 3 ? column.width - middle.side : middle.columns === 2 ? middle.half + middle.spacing : 0
                    y: middle.columns === 1 ? 2 * (middle.cardH + middle.spacing) : 0
                    width: middle.columns === 3 ? middle.side : middle.columns === 2 ? middle.half : column.width
                    height: middle.cardH
                    radius: Theme.radiusM
                    color: Theme.surface
                    border.width: 1
                    border.color: Theme.alpha(Theme.outline, 0.7)

                    Label {
                        x: 16; y: 14
                        text: qsTr("Audio formats")
                        color: Theme.text
                        font.pixelSize: 16
                        font.weight: Font.Medium
                    }
                    Label {
                        anchors.right: parent.right
                        anchors.rightMargin: 16
                        y: 18
                        text: root.formats.length === 1 ? qsTr("1 format") : qsTr("%1 formats").arg(root.formats.length)
                        color: Theme.textMuted
                        font.pixelSize: 12
                    }

                    Item {
                        id: donut
                        x: 16
                        y: 52
                        width: 128
                        height: 128

                        Repeater {
                            model: root.formats
                            delegate: Shape {
                                required property var modelData
                                objectName: "formatArc"
                                anchors.fill: parent
                                layer.enabled: true
                                layer.samples: 4
                                ShapePath {
                                    strokeColor: modelData.color
                                    strokeWidth: 14
                                    fillColor: "transparent"
                                    capStyle: ShapePath.FlatCap
                                    PathAngleArc {
                                        centerX: donut.width / 2
                                        centerY: donut.height / 2
                                        radiusX: donut.width / 2 - 8
                                        radiusY: donut.height / 2 - 8
                                        startAngle: modelData.start
                                        sweepAngle: modelData.sweep
                                    }
                                }
                            }
                        }
                        MouseArea { // a piece of the ring opens the songs of its format
                            id: ring
                            objectName: "formatRing"
                            anchors.fill: parent
                            hoverEnabled: true
                            readonly property var under: containsMouse ? at(mouseX, mouseY) : null
                            cursorShape: under ? Qt.PointingHandCursor : Qt.ArrowCursor
                            function at(px, py) {
                                const dx = px - width / 2, dy = py - height / 2
                                const r = Math.sqrt(dx * dx + dy * dy)
                                if (r > width / 2 + 2 || r < width / 2 - 20)
                                    return null
                                let a = Math.atan2(dy, dx) * 180 / Math.PI // 0 = right, clockwise, as the arcs count
                                if (a < -90) a += 360
                                return root.formats.find(f => a >= f.start - 2 && a <= f.start + f.sweep + 2) || null
                            }
                            onClicked: (mouse) => {
                                const f = at(mouse.x, mouse.y)
                                if (f) root.app.showFormat(f.key)
                            }
                        }
                        Column {
                            anchors.centerIn: parent
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: root.info.songs || 0
                                color: Theme.text
                                font.pixelSize: 22
                                font.weight: Font.Medium
                            }
                            Label {
                                anchors.horizontalCenter: parent.horizontalCenter
                                text: qsTr("tracks")
                                color: Theme.textMuted
                                font.pixelSize: 11
                            }
                        }
                    }

                    Column {
                        x: donut.x + donut.width + 16
                        y: 52
                        width: parent.width - x - 12
                        spacing: 8
                        Repeater {
                            model: root.formats
                            delegate: Item {
                                id: legend
                                required property var modelData
                                objectName: "formatLegend"
                                width: parent ? parent.width : 0
                                height: legendRow.height
                                Rectangle {
                                    anchors.fill: parent
                                    anchors.margins: -4
                                    radius: 8
                                    color: Theme.cardHigh
                                    visible: legendArea.containsMouse || (!!ring.under && ring.under.key === legend.modelData.key)
                                }
                                Row {
                                    id: legendRow
                                    spacing: 8
                                    Rectangle {
                                        width: 10; height: 10; radius: 5
                                        anchors.verticalCenter: parent.verticalCenter
                                        color: legend.modelData.color
                                    }
                                    Column {
                                        Label {
                                            text: legend.modelData.name
                                            color: Theme.text
                                            font.pixelSize: 13
                                            font.weight: Font.Medium
                                        }
                                        Label {
                                            text: qsTr("%1 tracks · %2%").arg(legend.modelData.count).arg(legend.modelData.percent.toFixed(1))
                                            color: Theme.textMuted
                                            font.pixelSize: 11
                                        }
                                    }
                                }
                                MouseArea {
                                    id: legendArea
                                    anchors.fill: parent
                                    anchors.margins: -4
                                    hoverEnabled: true
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.app.showFormat(legend.modelData.key)
                                }
                            }
                        }
                    }
                }
            }

            // ---- most played ----------------------------------------------------------
            Flow {
                id: tops
                Layout.fillWidth: true
                spacing: 12
                readonly property int columns: column.width >= 1000 ? 3 : column.width >= 660 ? 2 : 1
                readonly property real cardW: Math.floor((column.width - (columns - 1) * spacing) / columns)

                TopCard {
                    objectName: "topCard_songs"
                    width: tops.cardW
                    heading: qsTr("Most played songs")
                    icon: "note"
                    kind: "songs"
                    rows: root.songs
                    onViewAll: root.app.push("top", "songs")
                    onRowClicked: (i) => Player.playIds(Library.topSongs().map(r => Number(r.key)), i)
                }
                TopCard {
                    objectName: "topCard_albums"
                    width: tops.cardW
                    heading: qsTr("Most played albums")
                    icon: "album"
                    kind: "albums"
                    rows: root.albums
                    onViewAll: root.app.push("top", "albums")
                    onRowClicked: (i) => root.app.showAlbum(root.albums[i].key)
                }
                TopCard {
                    objectName: "topCard_artists"
                    width: tops.cardW
                    heading: qsTr("Most played artists")
                    icon: "person"
                    kind: "artists"
                    rows: root.artists
                    onViewAll: root.app.push("top", "artists")
                    onRowClicked: (i) => root.app.showArtist(root.artists[i].key)
                }
            }
        }
    }
}

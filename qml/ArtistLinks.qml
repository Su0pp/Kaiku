import QtQuick
import QtQuick.Controls.Basic

// Artist names as links: "A, B" where each name opens that artist.
// With no names it shows `fallback` as plain text (Unknown Artist).
//
// When the names do not fit, whole names are shown while they fit and the first
// one that does not is cut with an ellipsis ("A, B, C, Artis…"); the rest are
// left out. With `marquee` nothing is cut: the whole list slides back and forth.
Item {
    id: root

    property var names: []
    property string fallback
    property color color: Theme.textMuted
    property color hoverColor: Theme.text
    property int pixelSize: 13
    property bool marquee: false
    // how many names are visible, and whether the last of them is cut (for tests)
    readonly property int shownCount: {
        let n = 0
        for (const p of placed)
            if (p.w > 0)
                ++n
        return n
    }
    readonly property bool cut: {
        if (marquee || placed.length === 0)
            return false
        for (const p of placed)
            if (p.cut)
                return true
        return shownCount < names.length
    }
    // the width everything would take without cutting (for layouts that size to the names)
    readonly property real naturalWidth: {
        if (names.length === 0)
            return plain.implicitWidth
        let w = 0
        for (let i = 0; i < names.length; ++i)
            w += (naturals[i] || 0)
        return w + Math.max(0, names.length - 1) * sepWidth
    }
    signal artistClicked(string name)

    implicitHeight: names.length > 0 ? probe.implicitHeight : plain.implicitHeight
    clip: marquee

    // [{x, w, sep, cut}] for every name, from the widths the labels would like to have
    property var naturals: []     // width each name wants (without the separator)
    property var placed: []
    property real sepWidth: 0

    function relayout() {
        const out = []
        let x = 0
        let stop = false
        const n = names.length
        for (let i = 0; i < n; ++i) {
            const nat = (naturals[i] || 0) + (i < n - 1 ? sepWidth : 0)
            const room = marquee ? nat : width - x
            if (!stop && !marquee && room < 24 && i > 0) {
                // too little room left for any of this name: cut the one before it instead, so the "…" still
                // says there are more names
                const prev = out[i - 1]
                prev.w = Math.max(0, Math.min(prev.w, (naturals[i - 1] || 0) - 1))
                prev.sep = false
                prev.cut = true
                x = prev.x + prev.w
                stop = true
            }
            if (stop || (!marquee && room < 24)) {
                out.push({x: x, w: 0, sep: false, cut: false})
                stop = true
                continue
            }
            let w = Math.min(nat, room)
            const cutIt = w < nat - 0.5
            // only the ", " after it does not fit: the name itself would show whole, with no sign that more
            // names follow, so cut a little of the name too
            if (cutIt && w > (naturals[i] || 0) - 1)
                w = Math.max(0, (naturals[i] || 0) - 1)
            out.push({x: x, w: w, sep: !cutIt && i < n - 1, cut: cutIt})
            x += w
            if (cutIt)
                stop = true
        }
        // no dangling ", " in front of a name that was left out
        for (let i = 0; i < n - 1; ++i)
            if (out[i].sep && out[i + 1].w === 0)
                out[i].sep = false
        placed = out
        strip.stripWidth = x
    }
    // The widths the names want, read back from the labels. Runs after every change of the
    // names, also when the new list looks the same (the same artist on the next song).
    function remeasure() {
        const arr = []
        for (let i = 0; i < repeater.count; ++i) {
            const it = repeater.itemAt(i)
            arr.push(it ? it.naturalWidth : 0)
        }
        naturals = arr
        relayout()
    }
    // one measuring pass after a burst of changes; a Timer dies with this item, unlike a delayed call
    function scheduleMeasure() { measureTimer.restart() }
    Timer {
        id: measureTimer
        interval: 0
        onTriggered: root.remeasure()
    }
    onNamesChanged: scheduleMeasure()
    onWidthChanged: relayout()
    onSepWidthChanged: relayout()
    onMarqueeChanged: relayout()
    onPixelSizeChanged: scheduleMeasure()

    // measures a separator and the line height
    Label {
        id: probe
        visible: false
        text: ", "
        font.pixelSize: root.pixelSize
        onImplicitWidthChanged: { root.sepWidth = implicitWidth; root.scheduleMeasure() }
        Component.onCompleted: root.sepWidth = implicitWidth
    }

    Label {
        id: plain
        anchors.left: parent.left
        anchors.right: parent.right
        visible: root.names.length === 0
        text: root.fallback
        color: root.color
        font.pixelSize: root.pixelSize
        elide: Text.ElideRight
    }

    Item {
        id: strip
        property real stripWidth: 0
        height: parent.height
        width: stripWidth
        visible: root.names.length > 0

        Repeater {
            id: repeater
            model: root.names

            delegate: Item {
                id: part
                required property int index
                required property string modelData
                readonly property var spot: root.placed[index] || ({x: 0, w: 0, sep: false, cut: false})
                x: spot.x
                width: spot.w
                height: strip.height
                visible: spot.w > 0

                Label {
                    id: nameLabel
                    objectName: "artistName"
                    // full width until cut; the separator, when there is one, sits after it
                    width: Math.max(0, part.spot.w - (part.spot.sep || (part.index < root.names.length - 1 && !part.spot.cut) ? root.sepWidth : 0))
                    text: part.modelData
                    color: area.containsMouse ? root.hoverColor : root.color
                    font.pixelSize: root.pixelSize
                    font.underline: area.containsMouse
                    elide: Text.ElideRight
                    readonly property bool truncated: implicitWidth > width + 0.5

                    // measured at its natural width, whatever it is shown at
                    Label {
                        id: natural
                        visible: false
                        text: part.modelData
                        font: nameLabel.font
                    }

                    MouseArea {
                        id: area
                        objectName: "artistLink"
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: root.artistClicked(part.modelData)
                    }
                }
                Label {
                    anchors.left: nameLabel.right
                    visible: part.spot.sep
                    text: ", "
                    color: root.color
                    font.pixelSize: root.pixelSize
                }

                readonly property real naturalWidth: natural.implicitWidth
                onNaturalWidthChanged: root.scheduleMeasure()
                Component.onCompleted: root.scheduleMeasure()
            }
        }
    }

    MarqueeShift {
        target: strip
        contentWidth: strip.stripWidth
        active: root.marquee && root.names.length > 0
    }
}

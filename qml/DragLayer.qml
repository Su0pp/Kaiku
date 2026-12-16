import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Drag and drop between the lists of the app. A song row starts a drag (begin / move / end);
// whatever is under the pointer and has registered itself as a target gets told about it.
//
// A target is any Item that calls register(item) and has these functions (all optional but dndDrop):
//   dndAccepts(dnd)          -> bool   (default: true)
//   dndOver(dnd, x, y)                 pointer is over it, x/y in its own coordinates
//   dndLeave()
//   dndDrop(dnd, x, y)
// Targets with `dndFull: true` stay live while the full-screen player is open (all others sleep).
Item {
    id: root

    property bool fullOpen: false

    // what is being dragged
    readonly property bool active: d.active
    property var ids: []
    property string label: ""
    property string kind: ""          // the list it came from: songs | queue | playlist | …
    property int row: -1              // its row there
    property real playlistId: 0
    readonly property var hover: d.hover
    property real sx: 0               // pointer, in window coordinates
    property real sy: 0

    function register(item) {
        if (d.targets.indexOf(item) < 0)
            d.targets = d.targets.concat([item])
    }
    function unregister(item) {
        d.targets = d.targets.filter(t => t !== item)
        if (d.hover === item)
            d.hover = null
    }

    function begin(src) {
        ids = src.ids
        label = src.label || ""
        kind = src.kind || ""
        row = src.row === undefined ? -1 : src.row
        playlistId = src.playlistId || 0
        d.active = true
        d.hover = null
    }
    function move(x, y) {
        if (!d.active)
            return
        sx = x
        sy = y
        const here = mapFromItem(null, x, y)
        ghost.x = here.x + 14
        ghost.y = here.y + 10
        const t = d.targetAt(x, y)
        if (t !== d.hover) {
            if (d.hover && d.hover.dndLeave)
                d.hover.dndLeave()
            d.hover = t
        }
        if (t && t.dndOver) {
            const p = t.mapFromItem(null, x, y)
            t.dndOver(root, p.x, p.y)
        }
    }
    // let go: the target under the pointer takes the songs
    function end() {
        if (!d.active)
            return
        const t = d.hover
        d.active = false
        d.hover = null
        if (t) {
            const p = t.mapFromItem(null, sx, sy)
            if (t.dndLeave)
                t.dndLeave()
            if (t.dndDrop)
                t.dndDrop(root, p.x, p.y)
        }
    }
    function cancel() {
        const t = d.hover
        d.active = false
        d.hover = null
        if (t && t.dndLeave)
            t.dndLeave()
    }

    QtObject {
        id: d
        property bool active: false
        property var hover: null
        property var targets: []

        function targetAt(x, y) {
            let best = null
            for (let i = 0; i < targets.length; ++i) {
                const t = targets[i]
                if (!t || !t.visible || t.width <= 0 || t.height <= 0)
                    continue
                if (root.fullOpen && !t.dndFull)
                    continue
                if (t.dndAccepts && !t.dndAccepts(root))
                    continue
                const p = t.mapFromItem(null, x, y)
                if (p.x < 0 || p.y < 0 || p.x > t.width || p.y > t.height)
                    continue
                if (!best || (t.dndFull ? 1 : 0) >= (best.dndFull ? 1 : 0))
                    best = t
            }
            return best
        }
    }

    // the thing that follows the pointer
    Rectangle {
        id: ghost
        objectName: "dragGhost"
        visible: root.active
        z: 10
        width: Math.min(260, ghostRow.implicitWidth + 28)
        height: 40
        radius: 20
        color: Theme.primaryContainer
        opacity: 0.94
        border.width: 1
        border.color: Theme.alpha(Theme.primary, 0.5)

        RowLayout {
            id: ghostRow
            anchors.fill: parent
            anchors.leftMargin: 14
            anchors.rightMargin: 14
            spacing: 8
            Icon {
                name: "note"
                size: 18
                color: Theme.text
            }
            Label {
                Layout.fillWidth: true
                text: root.label
                color: Theme.text
                font.pixelSize: 14
                elide: Text.ElideRight
            }
        }
    }
}

import QtQuick
import QtQuick.Controls.Basic
import Kaiku.Native

// The A-Z strip on the right edge of a long list (phone): drag a finger along it to jump to the songs, albums or
// artists that start with that letter; a big letter shows where you are. `runs` is [{letter, row}] from the model's
// letterIndex(): one entry for each stretch of rows that share a letter, in the order of the list.
Item {
    id: root

    property Item view                 // the ListView / GridView it moves
    property var runs: []
    property int bottomSpace: 0        // room kept free at the bottom (the player bar)

    readonly property bool active: Platform.isMobile && runs.length > 2 && !!view && view.visible
    readonly property alias dragging: touch.pressed
    // the stretch that is at the top of the list now
    property int current: 0
    readonly property real step: strip.height / Math.max(1, runs.length)

    visible: active
    width: 26
    anchors.right: parent.right
    anchors.top: parent.top
    anchors.bottom: parent.bottom
    anchors.bottomMargin: bottomSpace

    function indexAtY(y) {
        return Math.max(0, Math.min(runs.length - 1, Math.floor(y / step)))
    }
    function jumpTo(i) {
        if (i < 0 || i >= runs.length || !view)
            return
        current = i
        view.positionViewAtIndex(runs[i].row, ListView.Beginning)
        view.returnToBounds()
    }
    // follows the list while it is scrolled by other means
    function follow() {
        if (!view || runs.length === 0 || touch.pressed)
            return
        const top = view.indexAt(view.width / 2, view.contentY + 4)
        if (top < 0)
            return
        let lo = 0, hi = runs.length - 1
        while (lo < hi) { // the last stretch that starts at or before `top`
            const mid = (lo + hi + 1) >> 1
            if (runs[mid].row <= top) lo = mid
            else hi = mid - 1
        }
        current = lo
    }
    Connections {
        target: root.view
        function onContentYChanged() { root.follow() }
    }
    onRunsChanged: { current = Math.min(current, Math.max(0, runs.length - 1)); follow() }

    Item {
        id: strip
        anchors.fill: parent
        anchors.topMargin: 8
        anchors.bottomMargin: 8

        Repeater {
            model: root.runs
            delegate: Text {
                required property int index
                required property var modelData
                y: index * root.step
                width: strip.width
                height: root.step
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: modelData.letter
                font.pixelSize: Math.max(8, Math.min(12, root.step * 0.8))
                font.weight: index === root.current ? Font.Bold : Font.Medium
                color: index === root.current ? Theme.primary : Theme.textDim
            }
        }
    }

    MouseArea {
        id: touch
        objectName: "alphaTouch"
        anchors.fill: parent
        preventStealing: true
        onPressed: mouse => root.jumpTo(root.indexAtY(mouse.y - strip.y))
        onPositionChanged: mouse => {
            const i = root.indexAtY(mouse.y - strip.y)
            if (i !== root.current)
                root.jumpTo(i)
        }
    }

    // the letter you are on, large, next to the finger
    Rectangle {
        id: bubble
        objectName: "alphaBubble"
        readonly property real fingerY: strip.y + root.current * root.step + root.step / 2
        visible: opacity > 0
        opacity: touch.pressed ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 120 } }
        width: 64
        height: 64
        radius: 32
        x: -width - 16
        y: Math.max(-root.y + 8, Math.min(fingerY - height / 2, root.parent.height - root.y - height - 8))
        color: Theme.primary
        Text {
            anchors.centerIn: parent
            text: root.runs.length > 0 ? root.runs[Math.min(root.current, root.runs.length - 1)].letter : ""
            color: Theme.textOnPrimary
            font.pixelSize: 30
            font.weight: Font.Bold
        }
    }
}

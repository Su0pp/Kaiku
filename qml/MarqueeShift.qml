import QtQuick

// Slides `target` left and back when it is wider than this item (a title or an
// artist list that does not fit): wait, scroll to the end, wait, scroll back.
// Put it next to the clipped content; it only moves `target.x`.
Item {
    id: root

    property Item target
    property real contentWidth: 0
    property bool active: true      // (not "enabled": Item already has that)
    readonly property real overflow: Math.max(0, contentWidth - width)
    readonly property bool scrolling: active && overflow > 1

    visible: false
    width: parent ? parent.width : 0

    onScrollingChanged: if (!scrolling && target) target.x = 0
    onOverflowChanged: if (scrolling) anim.restart()

    SequentialAnimation {
        id: anim
        running: root.scrolling
        loops: Animation.Infinite
        PauseAnimation { duration: 1800 }
        NumberAnimation {
            target: root.target
            property: "x"
            to: -root.overflow
            duration: Math.max(1200, root.overflow * 28)
            easing.type: Easing.InOutSine
        }
        PauseAnimation { duration: 1800 }
        NumberAnimation {
            target: root.target
            property: "x"
            to: 0
            duration: Math.max(1200, root.overflow * 28)
            easing.type: Easing.InOutSine
        }
    }
}

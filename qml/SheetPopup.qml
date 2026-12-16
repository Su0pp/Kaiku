import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic

// A popup menu that is a bottom sheet on the phone (full width, rounded top corners, dimmed window behind,
// sliding up from the bottom edge, clear of the gesture bar) and a small floating menu at `anchorPoint` on the
// desktop. The content, set by the user of this type, is the same in both.
Popup {
    id: root

    property var app
    readonly property bool sheet: app ? app.compact : false
    property point anchorPoint
    // how far the sheet is below its resting place: it slides up from there when it opens, goes back there when
    // it closes, and follows a finger that drags it down
    property real slide: 0
    property real swipeZone: 84   // the height of the strip (grab handle and header) that can be swiped down
    onSlideChanged: if (visible && sheet) place()

    parent: Overlay.overlay
    modal: sheet
    focus: true
    dim: sheet
    Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, 0.55) }
    padding: 8
    topPadding: sheet ? 18 : 8
    bottomPadding: 8 + (sheet && app ? app.rawSafeBottom : 0)
    width: 268
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    // Keeps the menu inside the window. Its height is only known once its entries exist, so this runs again
    // whenever the height changes.
    function place() {
        if (!parent)
            return
        width = sheet ? parent.width : 268
        if (sheet) {
            x = 0
            y = parent.height - implicitHeight + slide
        } else {
            x = Math.max(8, Math.min(anchorPoint.x, parent.width - width - 8))
            y = Math.max(8, Math.min(anchorPoint.y, parent.height - implicitHeight - 8))
        }
    }
    onImplicitHeightChanged: if (visible) place()
    onAboutToShow: {
        slide = sheet ? slideDistance() : 0
        place()
    }
    function slideDistance() { return implicitHeight + 70 }
    // (the width follows the window by being set here, not by a binding: a binding on the window's width
    // made the layouts inside re-arrange during every window resize, and that crashed Qt 6.4 now and then)
    Connections {
        target: root.parent
        function onWidthChanged() { if (root.visible) root.place() }
        function onHeightChanged() { if (root.visible) root.place() }
    }

    enter: Transition {
        enabled: root.sheet
        NumberAnimation { target: root; property: "slide"; to: 0; duration: root.sheet ? 320 : 0; easing.type: Easing.OutQuint }
        NumberAnimation { target: root.contentItem; property: "opacity"; from: 0; to: 1; duration: root.sheet ? 200 : 0 }
    }
    exit: Transition {
        enabled: root.sheet
        NumberAnimation { target: root; property: "slide"; to: root.slideDistance(); duration: root.sheet ? 220 : 0; easing.type: Easing.InCubic }
    }
    NumberAnimation { id: settleBack; target: root; property: "slide"; to: 0; duration: 200; easing.type: Easing.OutCubic }

    background: Item {
        // swiping the sheet down (by its header or the grabber; the list scrolls by itself) puts it away
        // (only the top strip takes the swipe: a drag anywhere else is the list scrolling)
        Item {
            width: parent.width
            height: root.swipeZone
            DragHandler {
                id: swipe
                // (the speed is worked out here, from the time of each move, so that a flick puts the sheet away
                // and a slow pull that stops does not)
                property real lastY: 0
                property real lastTime: 0
                property real speed: 0
                enabled: root.sheet
                target: null
                xAxis.enabled: false
                yAxis.enabled: true
                onCentroidChanged: {
                    if (!active)
                        return
                    const y = centroid.scenePosition.y
                    const now = Date.now()
                    if (lastTime > 0 && now > lastTime)
                        speed = (y - lastY) / (now - lastTime) * 1000
                    lastY = y
                    lastTime = now
                    root.slide = Math.max(0, y - centroid.scenePressPosition.y)   // (scene coordinates: the sheet itself moves)
                }
                onActiveChanged: {
                    if (active) {
                        settleBack.stop()
                        lastTime = 0
                        speed = 0
                        return
                    }
                    const flick = Date.now() - lastTime < 120 && speed > 900
                    if (root.slide > root.implicitHeight * 0.3 || flick)
                        root.close()
                    else
                        settleBack.start()
                }
            }
        }
        Rectangle {
            // (on the phone it reaches below the window so that only the top corners are round)
            width: parent.width
            height: parent.height + (root.sheet ? 60 : 0)
            radius: root.sheet ? 28 : 22
            color: Theme.card
            border.color: Theme.outline
            border.width: 1
        }
        Rectangle { // the grabber
            visible: root.sheet
            anchors.horizontalCenter: parent.horizontalCenter
            y: 8
            width: 36
            height: 4
            radius: 2
            color: Theme.outline
        }
    }
}

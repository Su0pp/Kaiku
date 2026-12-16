import QtQuick

// Mouse-wheel and touchpad scrolling for a list or grid, at the speed set in
// Theme. Put one inside the view and point `view` at it:
//
//     ListView { id: list; WheelScroll { view: list } }
WheelHandler {
    id: root

    property Flickable view
    property real step: Theme.wheelStep
    // Mouse notches glide to their target instead of jumping; `smooth` turns
    // that off (touchpads already report fine-grained movement and move directly).
    property bool smooth: true
    property int duration: (typeof appSettings !== "undefined" && !appSettings.smoothScrolling) ? 0 : Theme.scrollDuration
    signal scrolled   // the user moved the view with the wheel

    readonly property bool animating: glide.running

    // (a handler has no default property, so these hang off properties)
    property NumberAnimation glideAnimation: NumberAnimation {
        id: glide
        target: root.view
        property: "contentY"
        easing.type: Easing.OutCubic
    }
    // Grabbing the view (drag, touch flick) ends a glide.
    property Connections movementWatch: Connections {
        target: root.view
        function onMovementStarted() { glide.stop() }
    }

    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad

    onWheel: (event) => {
        if (!view)
            return
        // Touchpads report exact pixels, in amounts that are not a whole number of
        // 120-unit steps. A wheel notch is exactly 120 (or a multiple). Some
        // systems label every pointer a "touchpad" and add a small pixel delta to
        // each notch, so the device type cannot be trusted: go by the numbers.
        const notch = event.angleDelta.y !== 0 && event.angleDelta.y % 120 === 0
        const touchpad = !notch
        let dy
        if (notch)
            dy = event.angleDelta.y / 120 * step
        else if (event.pixelDelta.y !== 0)
            dy = event.pixelDelta.y * 2
        else
            dy = event.angleDelta.y / 120 * step
        if (typeof debugWheel !== "undefined" && debugWheel)
            console.log("wheel: device=" + (event.device ? event.device.name + " type=" + event.device.type : "none")
                        + " angleDelta=" + event.angleDelta.x + "," + event.angleDelta.y
                        + " pixelDelta=" + event.pixelDelta.x + "," + event.pixelDelta.y
                        + " notch=" + notch + " step=" + step + " -> moves " + dy + " px")
        scrolled()
        view.cancelFlick()
        const maxY = view.originY + Math.max(0, view.contentHeight - view.height)
        // Scrolling again mid-glide adds to where the glide was heading.
        const from = glide.running ? glide.to : view.contentY
        const to = Math.max(view.originY, Math.min(maxY, from - dy))
        if (smooth && notch && duration > 0) {
            glide.stop()
            glide.from = view.contentY
            glide.to = to
            glide.duration = root.duration
            glide.start()
        } else {
            glide.stop()
            view.contentY = to
        }
    }
}

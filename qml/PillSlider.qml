import QtQuick
import QtQuick.Controls.Basic

// A slim track with a tall pill handle, like the M3 Expressive slider.
Slider {
    id: s

    property real trackHeight: 6
    property real handleHeight: 24
    property color trackColor: Theme.cardHigh
    property color fillColor: Theme.primary

    background: Rectangle {
        x: s.leftPadding
        y: s.topPadding + s.availableHeight / 2 - height / 2
        width: s.availableWidth
        height: s.trackHeight
        radius: height / 2
        color: s.trackColor

        Rectangle {
            width: s.visualPosition * parent.width
            height: parent.height
            radius: height / 2
            color: s.fillColor
        }
    }
    handle: Rectangle {
        x: s.leftPadding + s.visualPosition * (s.availableWidth - width)
        y: s.topPadding + s.availableHeight / 2 - height / 2
        width: s.pressed ? 3 : 5
        height: s.handleHeight
        radius: width / 2
        color: s.fillColor
        visible: s.enabled
        Behavior on width {
            NumberAnimation { duration: 100 }
        }
    }
}

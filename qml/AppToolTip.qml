import QtQuick
import QtQuick.Controls.Basic

// A hover label in the app's colours (the stock one is a pale yellow box).
ToolTip {
    id: tip
    delay: 400
    timeout: -1
    padding: 0
    contentItem: Label {
        text: tip.text
        color: Theme.text
        font.pixelSize: 13
        leftPadding: 12
        rightPadding: 12
        topPadding: 7
        bottomPadding: 7
    }
    background: Rectangle {
        radius: 10
        color: Theme.cardHigh
        border.width: 1
        border.color: Theme.outline
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 120 } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 80 } }
}

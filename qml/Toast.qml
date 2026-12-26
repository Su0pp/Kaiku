import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A short message with one button ("Queue cleared  [Undo]"), at the bottom of the window.
//
//   toast.show("Queue cleared", "Undo", () => player.undoClearQueue())
Rectangle {
    id: root

    property string text
    property string actionText
    property var action: null
    property int duration: 8000
    property bool isError: false

    // ms: how long it stays (a short confirmation passes a short time; the default is for messages with a button)
    function show(text, actionText, action, ms) {
        isError = false
        duration = ms || 8000
        root.text = text
        root.actionText = actionText
        root.action = action
        opacity = 1
        timer.restart()
    }
    // Something went wrong: a red edge, and it stays a little longer. The same message coming
    // again (a run of missing files) is counted instead of stacking up.
    property int repeats: 1
    property string lastError
    function showError(text, actionText, action) {
        repeats = (isError && timer.running && lastError === text) ? repeats + 1 : 1
        lastError = text
        show(repeats > 1 ? qsTr("%1 (×%2)").arg(text).arg(repeats) : text, actionText, action)
        isError = true
        duration = 12000
        timer.restart()
    }
    function hide() {
        timer.stop()
        opacity = 0
    }

    opacity: 0
    visible: opacity > 0.01
    implicitWidth: row.implicitWidth + 36
    implicitHeight: Math.max(52, row.implicitHeight + 26)
    radius: 26
    color: Theme.cardHigh
    border.color: isError ? Theme.error : Theme.outline
    border.width: 1
    z: 900

    Behavior on opacity {
        NumberAnimation { duration: 160 }
    }

    Timer {
        id: timer
        interval: root.duration
        onTriggered: root.hide()
    }

    RowLayout {
        id: row
        anchors.centerIn: parent
        spacing: 14
        Label {
            objectName: "toastText"
            // (a phone has less room than a message can be long: then it wraps)
            Layout.maximumWidth: Math.max(120, Math.min(640, (root.parent ? root.parent.width : 640) - 24 - 36 - (actionButton.visible ? actionButton.implicitWidth + 14 : 0)))
            wrapMode: Text.Wrap
            maximumLineCount: 4
            elide: Text.ElideRight
            text: root.text
            color: Theme.text
            font.pixelSize: 14
        }
        PillButton {
            id: actionButton
            objectName: "toastAction"
            visible: root.actionText.length > 0
            implicitHeight: 34
            text: root.actionText
            onClicked: {
                const a = root.action
                root.hide()
                if (a)
                    a()
            }
        }
    }
}

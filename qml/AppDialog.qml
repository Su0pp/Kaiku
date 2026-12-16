import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

// One modal dialog for the whole window, used two ways:
//
//   dialog.ask("New playlist", "", "Name", "Create", false, name => ...)  // text prompt
//   dialog.confirm("Delete playlist?", "This cannot be undone.", "Delete", true, () => ...)
Popup {
    id: root

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true // without it Escape does not reach the dialog when it has no text box
    width: Math.min(420, parent.width - 32)
    padding: 28
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    property string heading
    property string message
    property string placeholder
    property string okText: qsTr("OK")
    property bool showInput: false
    property bool danger: false
    property bool showCancel: true
    property var callback: null

    readonly property string value: input.text

    function ask(heading, initial, placeholder, okText, callback) {
        root.heading = heading
        root.message = ""
        root.showInput = true
        root.showCancel = true
        root.danger = false
        root.placeholder = placeholder
        root.okText = okText
        root.callback = callback
        input.text = initial
        open()
    }

    function confirm(heading, message, okText, danger, callback) {
        root.heading = heading
        root.message = message
        root.showInput = false
        root.showCancel = true
        root.danger = danger
        root.okText = okText
        root.callback = callback
        open()
    }

    // A message with a single OK button.
    function info(heading, message) {
        root.heading = heading
        root.message = message
        root.showInput = false
        root.showCancel = false
        root.danger = false
        root.okText = qsTr("OK")
        root.callback = null
        open()
    }

    function accept() {
        if (showInput && input.text.trim().length === 0)
            return
        const cb = callback
        const text = input.text
        close()
        if (cb)
            cb(text)
    }

    onOpened: if (showInput) {
        input.forceActiveFocus()
        input.selectAll()
    }

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.55)
    }

    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    contentItem: ColumnLayout {
        spacing: 16

        Label {
            Layout.fillWidth: true
            text: root.heading
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.DemiBold
            wrapMode: Text.WordWrap
        }
        Label {
            Layout.fillWidth: true
            visible: root.message.length > 0
            text: root.message
            color: Theme.textDim
            font.pixelSize: 14
            wrapMode: Text.WordWrap
        }
        TextField {
            id: input
            Layout.fillWidth: true
            visible: root.showInput
            placeholderText: root.placeholder
            placeholderTextColor: Theme.textMuted
            color: Theme.text
            font.pixelSize: 16
            selectByMouse: true
            leftPadding: 18
            rightPadding: 18
            topPadding: 14
            bottomPadding: 14
            background: Rectangle {
                radius: 16
                color: Theme.surface
                border.width: 2
                border.color: input.activeFocus ? Theme.primary : "transparent"
            }
            onAccepted: root.accept()
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 8
            spacing: 10

            Item {
                Layout.fillWidth: true
            }
            PillButton {
                visible: root.showCancel
                text: qsTr("Cancel")
                filled: false
                onClicked: root.close()
            }
            PillButton {
                text: root.okText
                danger: root.danger
                enabled: !root.showInput || input.text.trim().length > 0
                onClicked: root.accept()
            }
        }
    }
}

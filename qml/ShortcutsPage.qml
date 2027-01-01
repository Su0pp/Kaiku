import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Every keyboard shortcut in one list. Click the keys of an action, press the new ones
// (Backspace takes them away, Esc keeps the old ones).
Item {
    id: root

    property var app
    readonly property alias flick: flick
    property string capturing          // id of the action waiting for keys
    property string message
    property bool messageIsError: false
    // [{header: "Playback"}, {id, label, display, ...}, ...]
    readonly property var rows: {
        Shortcuts.revision
        const out = []
        let group = ""
        for (const e of Shortcuts.list()) {
            if (e.group !== group) {
                group = e.group
                out.push({header: group})
            }
            out.push(e)
        }
        return out
    }
    readonly property bool anyChanged: { Shortcuts.revision; return Shortcuts.list().some(e => !e.isDefault) }

    function startCapture(id) {
        message = ""
        capturing = id
        capture.forceActiveFocus()
    }
    function stopCapture() {
        capturing = ""
    }
    onVisibleChanged: if (!visible) stopCapture()

    // takes the keys while an action waits for them
    Item {
        id: capture
        objectName: "shortcutCapture"
        focus: root.capturing.length > 0
        onActiveFocusChanged: if (!activeFocus) root.stopCapture()
        // without this the window's own shortcuts would act on the keys first
        Keys.onShortcutOverride: (event) => { event.accepted = root.capturing.length > 0 }
        Keys.onPressed: (event) => {
            if (root.capturing.length === 0)
                return
            event.accepted = true
            if (event.key === Qt.Key_Escape && event.modifiers === Qt.NoModifier) {
                root.stopCapture()
                return
            }
            let seq
            if ((event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete) && event.modifiers === Qt.NoModifier)
                seq = ""
            else {
                seq = Shortcuts.sequenceFromKey(event.key, event.modifiers)
                if (seq === "")
                    return // only a modifier so far
            }
            const why = Shortcuts.setSequence(root.capturing, seq)
            root.messageIsError = why.length > 0
            root.message = why
            if (why.length === 0)
                root.stopCapture()
        }
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: column.implicitHeight + (root.app ? root.app.barSpace : 12)
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        WheelScroll { view: flick }

        ColumnLayout {
            id: column
            width: Math.min(flick.width - 12, 760)
            spacing: 4

            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: 8
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Click the keys of an action and press new ones. Backspace removes them, Esc keeps the old ones.")
                    color: Theme.textDim
                    font.pixelSize: 14
                    wrapMode: Text.WordWrap
                }
                PillButton {
                    objectName: "shortcutsResetAll"
                    text: qsTr("Reset all")
                    filled: false
                    enabled: root.anyChanged
                    onClicked: {
                        root.message = ""
                        Shortcuts.resetAll()
                    }
                }
            }
            Label {
                objectName: "shortcutsMessage"
                Layout.fillWidth: true
                visible: root.message.length > 0
                text: root.message
                color: root.messageIsError ? Theme.error : Theme.textDim
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }

            Repeater {
                model: root.rows.length
                delegate: Item {
                    id: line
                    required property int index
                    readonly property var entry: root.rows[index] || ({})
                    readonly property bool header: entry.header !== undefined
                    readonly property bool waiting: !header && !entry.fixed && root.capturing === entry.id
                    Layout.fillWidth: true
                    Layout.topMargin: header && index > 0 ? 14 : 0
                    implicitHeight: header ? 30 : 46

                    Label {
                        visible: line.header
                        anchors.left: parent.left
                        anchors.leftMargin: 4
                        anchors.bottom: parent.bottom
                        text: line.header ? String(line.entry.header).toUpperCase() : ""
                        color: Theme.textMuted
                        font.pixelSize: 12
                        font.letterSpacing: 1.2
                        font.weight: Font.Medium
                    }

                    Rectangle {
                        visible: !line.header
                        anchors.fill: parent
                        radius: 14
                        color: Theme.alpha(Theme.text, 0.04)

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 16
                            anchors.rightMargin: 10
                            spacing: 10
                            Label {
                                Layout.fillWidth: true
                                text: line.entry.label || ""
                                color: Theme.text
                                font.pixelSize: 15
                                elide: Text.ElideRight
                            }
                            IconButton {
                                objectName: "shortcutReset_" + (line.entry.id || "")
                                visible: !line.header && !line.entry.fixed && !line.entry.isDefault
                                implicitWidth: 34
                                implicitHeight: 34
                                icon: "refresh"
                                iconSize: 18
                                onClicked: {
                                    root.message = ""
                                    Shortcuts.reset(line.entry.id)
                                }
                            }
                            Rectangle {
                                id: chip
                                objectName: line.entry.fixed ? "shortcutFixed" : "shortcutKey_" + (line.entry.id || "")
                                property string keysText: line.waiting ? qsTr("Press the keys…")
                                                          : (line.entry.display && line.entry.display.length > 0 ? line.entry.display : qsTr("None"))
                                Layout.preferredWidth: Math.max(96, chipLabel.implicitWidth + 28)
                                Layout.preferredHeight: 32
                                radius: 16
                                color: line.waiting ? Theme.primaryContainer : Theme.cardHigh
                                border.width: 2
                                border.color: line.waiting ? Theme.primary : "transparent"
                                opacity: line.entry.fixed ? 0.7 : 1
                                Label {
                                    id: chipLabel
                                    anchors.centerIn: parent
                                    text: chip.keysText
                                    color: line.entry.display && line.entry.display.length > 0 || line.waiting ? Theme.text : Theme.textMuted
                                    font.pixelSize: 13
                                    font.weight: Font.Medium
                                }
                                MouseArea {
                                    anchors.fill: parent
                                    enabled: !line.entry.fixed
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: root.startCapture(line.entry.id)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

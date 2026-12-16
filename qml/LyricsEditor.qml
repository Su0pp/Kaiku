import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Write or fix the lyrics of the playing song, and time them to the music.
//
//   lyricsEditor.openIt()
//
// Plain lines are saved as unsynced lyrics. To time them: start the song, put the cursor in the first
// line and press Ctrl+Enter as each line begins to be sung: the line gets a [mm:ss.xx] stamp and the
// cursor moves on. The result is written next to the song (<name>.lrc, or the Lyricsfile if it has one).
Popup {
    id: root

    property string problem
    readonly property alias editor: editor

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(820, parent.width - 48)
    height: Math.min(700, parent.height - 48)
    padding: 28
    closePolicy: Popup.CloseOnEscape

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.55)
    }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    function openIt() {
        problem = ""
        editor.text = lyrics.editText()
        editor.cursorPosition = 0
        open()
        editor.forceActiveFocus()
    }

    // the first and the end of the line the cursor is in
    function lineAt(pos) {
        const t = editor.text
        const start = t.lastIndexOf("\n", pos - 1) + 1
        let end = t.indexOf("\n", pos)
        if (end < 0)
            end = t.length
        return [start, end]
    }
    // puts the playing position in front of the cursor's line (in place of any stamp it has) and moves on
    function stampLine() {
        const [start, end] = lineAt(editor.cursorPosition)
        const line = editor.text.slice(start, end).replace(/^(\s*\[[0-9]+:[0-9.:]+\])+\s?/, "")
        const stamped = lyrics.stampText(player.position) + line
        editor.remove(start, end)
        editor.insert(start, stamped)
        let next = start + stamped.length
        if (next < editor.text.length)
            ++next // onto the next line
        else {
            editor.insert(next, "\n")
            next = editor.text.length
        }
        editor.cursorPosition = next
    }
    function clearStamps() {
        editor.text = editor.text.replace(/^(\s*\[[0-9]+:[0-9.:]+\])+\s?/gm, "")
    }
    function save() {
        const why = lyrics.saveEdited(editor.text)
        if (why.length > 0) {
            problem = why
            return
        }
        close()
    }

    contentItem: ColumnLayout {
        spacing: 12

        Label {
            Layout.fillWidth: true
            text: qsTr("Edit lyrics")
            color: Theme.text
            font.pixelSize: 22
            font.weight: Font.DemiBold
        }
        Label {
            Layout.fillWidth: true
            text: player.hasCurrent ? player.title + " — " + player.artist : ""
            color: Theme.textDim
            font.pixelSize: 14
            elide: Text.ElideRight
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("One line per lyric line. To time them, play the song and press Ctrl+Enter as each line starts: it gets its time and the cursor moves to the next line. Lines without a time are saved as plain lyrics.")
            color: Theme.textMuted
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }
        Label {
            objectName: "lyWordsNote"
            Layout.fillWidth: true
            visible: lyrics.wordSynced
            text: qsTr("These lyrics have word timings. Saving keeps the lines and their times, but not the words' own times.")
            color: Theme.textMuted
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }

        // a little transport, so the song can be played and rewound without leaving the window
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            IconButton {
                objectName: "lyPlay"
                icon: player.playing ? "pause" : "play"
                onClicked: player.toggle()
            }
            IconButton {
                objectName: "lyBack"
                icon: "previous"
                onClicked: player.seek(Math.max(0, player.position - 5000))
            }
            Label {
                objectName: "lyPosition"
                text: Theme.fmt(player.position) + " / " + Theme.fmt(player.duration)
                color: Theme.textDim
                font.pixelSize: 14
            }
            Item { Layout.fillWidth: true }
            PillButton {
                objectName: "lyStamp"
                text: qsTr("Stamp line")
                icon: "clock"
                filled: false
                implicitHeight: 38
                onClicked: {
                    root.stampLine()
                    editor.forceActiveFocus()
                }
            }
            PillButton {
                objectName: "lyClearStamps"
                text: qsTr("Remove times")
                filled: false
                implicitHeight: 38
                onClicked: root.clearStamps()
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            radius: 14
            color: Theme.surface
            border.width: 2
            border.color: editor.activeFocus ? Theme.primary : "transparent"
            clip: true

            ScrollView {
                anchors.fill: parent
                anchors.margins: 6
                TextArea {
                    id: editor
                    objectName: "lyEditor"
                    color: Theme.text
                    selectedTextColor: Theme.textOnPrimary
                    selectionColor: Theme.primary
                    font.pixelSize: 15
                    font.family: "monospace"
                    wrapMode: TextEdit.Wrap
                    selectByMouse: true
                    background: null
                    placeholderText: qsTr("Paste or type the lyrics here")
                    placeholderTextColor: Theme.textMuted
                    Keys.onPressed: (event) => {
                        if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && (event.modifiers & Qt.ControlModifier)) {
                            root.stampLine()
                            event.accepted = true
                        }
                    }
                }
            }
        }

        Label {
            objectName: "lyError"
            Layout.fillWidth: true
            visible: root.problem.length > 0
            text: root.problem
            color: Theme.error
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Item { Layout.fillWidth: true }
            PillButton {
                objectName: "lyCancel"
                text: qsTr("Cancel")
                filled: false
                onClicked: root.close()
            }
            PillButton {
                objectName: "lySave"
                text: qsTr("Save")
                onClicked: root.save()
            }
        }
    }
}

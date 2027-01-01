import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Fix how a lyric line is spelled in Latin letters.
//
//   romanEditor.openFor(line)     (a row of lyrics.lines; -1 = the first one that has a spelling)
//
// A wrong reading of a word is fixed for every song; the line's own field changes just that line.
Popup {
    id: root

    property var app
    property int line: 0
    property var info: ({})
    readonly property var words: info.words || []
    readonly property bool phone: !!app && app.compact

    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: phone ? 24 + (app ? app.safeTop : 0) : Math.round((parent.height - height) / 2) // clear of the on-screen keyboard
    modal: true
    dim: true
    focus: true
    width: Math.min(560, parent.width - (phone ? 24 : 48))
    padding: phone ? 18 : 28
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle { color: Theme.alpha("#000000", 0.55) }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    function openFor(row) {
        if (row < 0 || Lyrics.romanText(row).length === 0) {
            const from = row
            row = beside(from, 1)
            if (row < 0) row = beside(from, -1)
            if (row < 0) return
        }
        show(row)
        open()
    }
    function show(row) {
        line = row
        info = Lyrics.romanInfo(row)
        lineField.text = info.latin || ""
    }
    // the next line in that direction that has a spelling, -1 = none
    function beside(row, step) {
        const n = Lyrics.lines.rowCount()
        for (let i = row + step; i >= 0 && i < n; i += step)
            if (Lyrics.romanText(i).length > 0) return i
        return -1
    }

    // writes what was typed; called when a field is left, on Enter, and before anything else happens
    function applyWord(word, was, text) {
        if (text.trim() !== was) {
            Lyrics.correctWord(word, text)
            Qt.callLater(show, line) // not at once: it replaces the field that is telling us
        }
    }
    function applyLine() {
        if (lineField.text.trim() !== (info.latin || "")) {
            Lyrics.correctLine(line, lineField.text)
            show(line)
        }
    }
    Connections { // another song: its lines are not these
        target: Player
        function onCurrentChanged() { if (root.opened) root.close() }
    }

    component Field: TextField {
        id: field
        implicitHeight: 42
        color: Theme.text
        font.pixelSize: 15
        leftPadding: 16
        rightPadding: 16
        selectByMouse: true
        inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText
        background: Rectangle {
            radius: 21
            color: Theme.surface
            border.color: field.activeFocus ? Theme.primary : "transparent"
            border.width: 2
        }
    }

    contentItem: ColumnLayout {
        spacing: 12

        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: qsTr("Fix the reading")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            IconButton {
                objectName: "romanOlder"
                icon: "chevronLeft"
                enabled: root.opened && root.beside(root.line, -1) >= 0
                onClicked: root.show(root.beside(root.line, -1))
            }
            IconButton {
                objectName: "romanNewer"
                icon: "chevronRight"
                enabled: root.opened && root.beside(root.line, 1) >= 0
                onClicked: root.show(root.beside(root.line, 1))
            }
        }
        Label {
            objectName: "romanText"
            Layout.fillWidth: true
            text: root.info.text || ""
            color: Theme.text
            font.pixelSize: 19
            wrapMode: Text.Wrap
        }

        Label {
            Layout.fillWidth: true
            visible: root.words.length > 0
            text: qsTr("Words (remembered for every song)")
            color: Theme.textMuted
            font.pixelSize: 13
        }
        GridLayout {
            Layout.fillWidth: true
            visible: root.words.length > 0
            columns: root.phone ? 1 : 2
            columnSpacing: 16
            rowSpacing: 8
            Repeater {
                model: root.words
                delegate: RowLayout {
                    id: wordRow
                    required property int index
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 10
                    Label {
                        Layout.preferredWidth: 84
                        text: wordRow.modelData.word
                        color: Theme.textDim
                        font.pixelSize: 17
                        horizontalAlignment: Text.AlignRight
                        elide: Text.ElideRight
                    }
                    Field {
                        objectName: "romanWord_" + wordRow.index
                        Layout.fillWidth: true
                        text: wordRow.modelData.latin
                        onEditingFinished: root.applyWord(wordRow.modelData.word, wordRow.modelData.latin, text)
                    }
                }
            }
        }

        Label {
            Layout.fillWidth: true
            text: qsTr("The whole line (this line only)")
            color: Theme.textMuted
            font.pixelSize: 13
        }
        Field {
            id: lineField
            objectName: "romanLine"
            Layout.fillWidth: true
            onEditingFinished: root.applyLine()
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 10
            PillButton {
                objectName: "romanReset"
                visible: !!root.info.corrected
                filled: false
                text: qsTr("Undo corrections")
                onClicked: {
                    Lyrics.resetRoman(root.line)
                    root.show(root.line)
                }
            }
            Item { Layout.fillWidth: true }
            PillButton {
                objectName: "romanDone"
                text: qsTr("Done")
                onClicked: {
                    forceActiveFocus() // the field being typed in is finished
                    root.close()
                }
            }
        }
    }
}

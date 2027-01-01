import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Write or fix the lyrics of the playing song, and time them to the music.
//
//   lyricsEditor.openIt()
//
// Two views of the same lyrics (lyrics.sync, see WordSync.h):
//  - Lines: plain text. Put the cursor in the first line and press Ctrl+Enter as each line begins to be sung: the line
//    gets a [mm:ss.xx] stamp and the cursor moves on.
//  - Words: press Space (or the big button) as each word is sung. A word that was tapped wrong can be clicked and
//    tapped again, or moved a little.
// The result is written next to the song: a Lyricsfile when words have times, otherwise <name>.lrc.
Popup {
    id: root

    property var app
    property string problem
    property int tab: 0              // 0 lines, 1 words
    property int queueRow: -1        // where the song is in the queue, to come back to it
    property real speedBefore: 1
    readonly property bool phone: !!app && app.compact
    readonly property alias editor: editor
    readonly property var sync: Lyrics.sync
    // the song ended and the next one plays: nothing can be timed until it is back
    readonly property bool away: opened && Lyrics.editId !== 0 && Player.currentId !== Lyrics.editId

    parent: Overlay.overlay
    x: Math.round((parent.width - width) / 2)
    y: phone && app ? app.safeTop + 8 : Math.round((parent.height - height) / 2)
    modal: true
    dim: true
    focus: true
    width: phone ? parent.width - 16 : Math.min(860, parent.width - 48)
    height: phone && app ? parent.height - app.safeTop - app.safeBottom - 16 : Math.min(740, parent.height - 48)
    padding: phone ? 14 : 28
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
        Lyrics.beginEdit()
        songTitle.text = Player.title + (Player.artist.length > 0 ? " — " + Player.artist : "")
        queueRow = Player.queuePosition
        speedBefore = Player.speed
        tab = 0
        editor.text = sync.text()
        editor.cursorPosition = 0
        open()
        editor.forceActiveFocus()
    }
    onClosed: {
        if (Player.speed !== speedBefore)
            Player.speed = speedBefore
        Lyrics.endEdit()
    }

    function showTab(n) {
        if (n === tab)
            return
        problem = ""
        if (n === 1) {
            sync.setText(editor.text)
            if (sync.sungLines === 0) {
                problem = qsTr("Write or paste the lyrics first.")
                return
            }
            sync.toFirstUnworded()
            tab = 1
            wordArea.forceActiveFocus()
            wordList.positionViewAtIndex(Math.min(sync.line, sync.lineCount - 1), ListView.Center)
        } else {
            editor.text = sync.text()
            tab = 0
            editor.forceActiveFocus()
        }
    }
    function backToSong() {
        const id = Lyrics.editId
        if (queueRow >= 0 && queueRow < Player.queueLength)
            Player.jumpTo(queueRow)
        if (Player.currentId !== id) { // the queue changed meanwhile
            Player.playNextIds([id])
            Player.next()
        }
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
        if (away)
            return
        const [start, end] = lineAt(editor.cursorPosition)
        const line = editor.text.slice(start, end).replace(/^(\s*\[[0-9]+:[0-9.:]+\])+\s?/, "")
        const stamped = Lyrics.stampText(Player.exactPosition()) + line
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
        if (tab === 0)
            sync.setText(editor.text)
        const why = Lyrics.saveEdit()
        if (why.length > 0) {
            problem = why
            return
        }
        close()
    }

    // --- words ---
    function tap() {
        if (away)
            return
        if (!Player.playing) { // the first tap would be a guess: start the song a little earlier instead
            Player.play()
            return
        }
        sync.tap(Player.exactPosition())
    }
    function undoTap() {
        const was = sync.back()
        if (was >= 0 && !away)
            Player.seek(Math.max(0, was - 1500))
    }
    function pick(line, word) {
        const at = sync.select(line, word)
        if (at >= 0 && !away)
            Player.seek(Math.max(0, at - 1000))
        wordArea.forceActiveFocus()
    }
    function timeText(ms) {
        return ms < 0 ? "–:––" : Lyrics.stampText(ms).slice(1, -1)
    }

    contentItem: ColumnLayout {
        spacing: root.phone ? 8 : 12

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: qsTr("Edit lyrics")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
                elide: Text.ElideRight
            }
            Repeater {
                model: [qsTr("Lines"), qsTr("Words")]
                delegate: PillButton {
                    required property int index
                    required property string modelData
                    objectName: index === 0 ? "lyTabLines" : "lyTabWords"
                    implicitHeight: 36
                    text: modelData
                    filled: root.tab === index
                    onClicked: root.showTab(index)
                }
            }
        }
        Label {
            id: songTitle
            Layout.fillWidth: true
            color: Theme.textDim
            font.pixelSize: 14
            elide: Text.ElideRight
        }
        Label {
            objectName: "lyHelp"
            Layout.fillWidth: true
            visible: !root.phone || root.tab === 0 && !editor.activeFocus
            text: root.tab === 0
                  ? (Platform.isMobile ? qsTr("One line per lyric line. To time them, play the song and press “Stamp line” as each line starts. Lines without any times are saved as plain lyrics.")
                                       : qsTr("One line per lyric line. To time them, play the song and press Ctrl+Enter as each line starts: it gets its time and the cursor moves to the next line. Lines without any times are saved as plain lyrics."))
                  : qsTr("Play the song and press Space as each word is sung. Backspace takes the last tap back and rewinds a little, ← and → move the marked word by 0.05 s. Click a word to continue from there.")
            color: Theme.textMuted
            font.pixelSize: 13
            wrapMode: Text.Wrap
        }

        // a little transport, so the song can be played and rewound without leaving the window
        RowLayout {
            Layout.fillWidth: true
            visible: !root.away
            spacing: root.phone ? 2 : 6
            IconButton {
                objectName: "lyPlay"
                icon: Player.playing ? "pause" : "play"
                onClicked: Player.toggle()
            }
            IconButton {
                objectName: "lyBack"
                icon: "previous"
                onClicked: Player.seek(Math.max(0, Player.position - 5000))
            }
            Label {
                objectName: "lyPosition"
                text: Theme.fmt(Player.position) + (root.phone ? "" : " / " + Theme.fmt(Player.duration))
                color: Theme.textDim
                font.pixelSize: 14
            }
            // slower is easier to follow; back to normal when the window closes
            PillButton {
                objectName: "lySpeed"
                implicitHeight: 34
                filled: Player.speed !== 1
                text: Player.speed + "×"
                onClicked: Player.speed = Player.speed > 0.8 ? 0.75 : Player.speed > 0.6 ? 0.5 : 1
            }
            Item { Layout.fillWidth: true }
            PillButton {
                objectName: "lyStamp"
                visible: root.tab === 0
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
                visible: root.tab === 0
                text: root.phone ? "" : qsTr("Remove times")
                icon: root.phone ? "delete" : ""
                filled: false
                implicitHeight: 38
                onClicked: root.clearStamps()
            }
            PillButton {
                objectName: "lyClearWords"
                visible: root.tab === 1
                text: root.phone ? "" : qsTr("Remove word times")
                icon: root.phone ? "delete" : ""
                filled: false
                implicitHeight: 38
                onClicked: { root.sync.clearWords(); wordArea.forceActiveFocus() }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: root.away
            spacing: 10
            Label {
                Layout.fillWidth: true
                text: qsTr("Another song is playing now. Your work is still here.")
                color: Theme.text
                font.pixelSize: 14
                wrapMode: Text.Wrap
            }
            PillButton {
                objectName: "lyReturn"
                implicitHeight: 38
                text: qsTr("Back to the song")
                onClicked: root.backToSong()
            }
        }

        // ---- lines
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.tab === 0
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

        // ---- words
        Item {
            id: wordArea
            objectName: "lyWords"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: root.tab === 1

            // these keys are the editor's here, not the app's shortcuts
            readonly property var own: [Qt.Key_Space, Qt.Key_Backspace, Qt.Key_Left, Qt.Key_Right]
            Keys.onShortcutOverride: (event) => { event.accepted = own.includes(event.key) && !(event.modifiers & ~Qt.KeypadModifier) }
            Keys.onPressed: (event) => {
                if (event.modifiers & ~Qt.KeypadModifier)
                    return
                if (event.key === Qt.Key_Space) { if (!event.isAutoRepeat) root.tap() }
                else if (event.key === Qt.Key_Backspace) { if (!event.isAutoRepeat) root.undoTap() }
                else if (event.key === Qt.Key_Left) root.sync.nudge(-50)
                else if (event.key === Qt.Key_Right) root.sync.nudge(50)
                else return
                event.accepted = true
            }

            Rectangle {
                anchors.fill: parent
                radius: 14
                color: Theme.surface
                border.width: 2
                border.color: wordArea.activeFocus ? Theme.primary : "transparent"
            }
            ListView {
                id: wordList
                objectName: "lyWordList"
                anchors.fill: parent
                anchors.margins: 8
                clip: true
                keyNavigationEnabled: false
                boundsBehavior: Flickable.StopAtBounds
                model: root.sync
                currentIndex: Math.min(root.sync.line, count - 1)
                highlightFollowsCurrentItem: true
                highlightMoveDuration: 180
                highlightRangeMode: ListView.ApplyRange
                preferredHighlightBegin: height * 0.3
                preferredHighlightEnd: height * 0.6
                ScrollBar.vertical: ScrollBar {}
                WheelScroll { view: wordList }

                delegate: Rectangle {
                    id: lineItem
                    required property int index
                    required property string text
                    required property var timeMs
                    required property var words
                    required property bool worded
                    readonly property bool here: index === root.sync.line
                    width: ListView.view.width - 10
                    height: words.length === 0 ? 22 : chips.implicitHeight + 16
                    radius: 12
                    color: here ? Theme.alpha(Theme.primary, 0.1) : "transparent"

                    Label {
                        id: stamp
                        x: 8
                        y: 14
                        width: root.phone ? 0 : 66
                        visible: !root.phone && lineItem.words.length > 0
                        text: root.timeText(lineItem.timeMs)
                        color: lineItem.worded ? Theme.primary : Theme.textMuted
                        font.pixelSize: 12
                    }
                    Flow {
                        id: chips
                        x: stamp.width + 12
                        y: 8
                        width: lineItem.width - x - 8
                        spacing: 4
                        Repeater {
                            model: lineItem.words
                            delegate: Rectangle {
                                id: chip
                                required property int index
                                required property var modelData
                                readonly property bool next: lineItem.here && index === root.sync.word
                                readonly property bool marked: lineItem.index === root.sync.adjustLine && index === root.sync.adjustWord
                                readonly property bool timed: modelData.timeMs >= 0
                                // sung already, while the song plays: shows whether the times are right
                                readonly property bool sung: timed && !root.away && Player.position >= modelData.timeMs
                                objectName: "lyWord_" + lineItem.index + "_" + index
                                width: chipText.implicitWidth + 16
                                height: root.phone ? 34 : 30
                                radius: 9
                                color: next ? Theme.primary : timed ? Theme.alpha(Theme.primary, sung ? 0.38 : 0.18) : Theme.alpha(Theme.text, 0.06)
                                border.width: marked && !next ? 2 : 0
                                border.color: Theme.tertiary
                                Label {
                                    id: chipText
                                    anchors.centerIn: parent
                                    text: chip.modelData.text.trim()
                                    color: chip.next ? Theme.textOnPrimary : chip.timed ? Theme.text : Theme.textDim
                                    font.pixelSize: 15
                                }
                                TapHandler { onTapped: root.pick(lineItem.index, chip.index) }
                                HoverHandler { cursorShape: Qt.PointingHandCursor }
                            }
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: root.tab === 1
            spacing: 8
            Label {
                objectName: "lyAdjust"
                Layout.fillWidth: true
                text: root.sync.adjustLine >= 0 ? "“" + root.sync.adjustText + "” " + root.timeText(root.sync.adjustTime)
                                                : qsTr("%1 of %2 lines done").arg(root.sync.wordedLines).arg(root.sync.sungLines)
                color: Theme.textDim
                font.pixelSize: 13
                elide: Text.ElideRight
            }
            PillButton {
                objectName: "lyEarlier"
                implicitHeight: 34
                filled: false
                enabled: root.sync.adjustLine >= 0
                text: "−0.05"
                onClicked: { root.sync.nudge(-50); wordArea.forceActiveFocus() }
            }
            PillButton {
                objectName: "lyLater"
                implicitHeight: 34
                filled: false
                enabled: root.sync.adjustLine >= 0
                text: "+0.05"
                onClicked: { root.sync.nudge(50); wordArea.forceActiveFocus() }
            }
            PillButton {
                objectName: "lyUndoTap"
                implicitHeight: 34
                filled: false
                text: qsTr("Back")
                onClicked: { root.undoTap(); wordArea.forceActiveFocus() }
            }
        }
        // the big button reacts when it is pressed, not when it is let go: that is when the word starts
        Rectangle {
            objectName: "lyTap"
            Layout.fillWidth: true
            visible: root.tab === 1
            implicitHeight: root.phone ? 92 : 52
            radius: root.phone ? 24 : height / 2
            color: tapArea.pressed ? Theme.alpha(Theme.primary, 0.75) : Theme.primaryContainer
            opacity: root.away || root.sync.line >= root.sync.lineCount ? 0.4 : 1
            Label {
                anchors.centerIn: parent
                width: parent.width - 24
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                text: root.sync.line >= root.sync.lineCount ? qsTr("All words are timed")
                    : !Player.playing ? (Platform.isMobile ? qsTr("Tap to play") : qsTr("Space: play"))
                    : Platform.isMobile ? qsTr("Tap on each word") : qsTr("Space on each word")
                color: Theme.text
                font.pixelSize: 16
                font.weight: Font.Medium
            }
            MouseArea {
                id: tapArea
                anchors.fill: parent
                enabled: !root.away && root.sync.line < root.sync.lineCount
                onPressed: { root.tap(); wordArea.forceActiveFocus() }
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

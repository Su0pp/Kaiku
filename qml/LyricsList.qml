import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The lines of the current song, or a message when there are none. Synced
// lyrics highlight the current line and keep it in the middle; clicking a line
// seeks to it. Scrolling away stops the following until Resync is pressed.
// Used by the lyrics panel and by the full-screen player (`big`).
Item {
    id: root

    signal romanRequested(int line)   // right click or a long press on a line that has a Latin spelling
    property bool big: false          // larger text for the full-screen player
    property string prefix: "lyrics"  // objectName prefix, so two lists can be told apart
    property bool onDark: false       // white text over the blurred cover
    readonly property alias list: list
    readonly property bool synced: Lyrics.synced
    // true after the user scrolled away from the current line
    property bool detached: false
    // the lines at the top and bottom edge fade out instead of ending at a hard cut
    property bool fadeEdges: big

    readonly property color currentColor: onDark ? "#ffffff" : Theme.primary
    readonly property color otherColor: onDark ? Qt.rgba(1, 1, 1, 0.34) : Theme.textDim
    readonly property color pastColor: onDark ? Qt.rgba(1, 1, 1, 0.34) : Theme.textMuted
    readonly property color mutedColor: onDark ? Qt.rgba(1, 1, 1, 0.6) : Theme.textMuted
    readonly property color mainColor: onDark ? "#ffffff" : Theme.text
    // word-synced lines: words already sung / still to come (opaque, they go into rich text)
    readonly property color sungColor: onDark ? "#ffffff" : Theme.primary
    readonly property color comingColor: onDark ? "#9b9bab" : Theme.textDim

    // where contentY has to be for row `index` to sit in the middle (NaN if the row is not built)
    function centeredY(index) {
        const it = list.itemAtIndex(index)
        if (!it)
            return NaN
        const maxY = list.originY + Math.max(0, list.contentHeight - list.height)
        return Math.max(list.originY, Math.min(maxY, it.y + it.height / 2 - list.height / 2))
    }
    // slides to `y`; a jump of more than a screen or so is not worth watching, it just happens
    function slideTo(y) {
        if (Math.abs(y - list.contentY) < 1) {
            scrollTween.stop()
            return
        }
        if (Math.abs(y - list.contentY) > list.height * 1.5) {
            scrollTween.stop()
            list.contentY = y
            settle.restart() // the rows around it have just been built and may have changed size
            return
        }
        scrollTween.stop()
        scrollTween.from = list.contentY
        scrollTween.to = y
        scrollTween.start()
    }
    function follow() {
        if (!root.visible || !root.synced || detached)
            return
        if (Lyrics.currentLine < 0) {
            slideTo(list.originY) // before the first line (the intro, or a song that just looped)
            return
        }
        const y = centeredY(Lyrics.currentLine)
        if (isNaN(y)) {
            scrollTween.stop()
            list.positionViewAtIndex(Lyrics.currentLine, ListView.Center) // far away: a seek
            settle.restart()
        } else {
            slideTo(y)
        }
    }
    onDetachedChanged: if (detached) scrollTween.stop()
    Connections {
        target: Lyrics
        function onCurrentLineChanged() { scrollAnim.restart() }
        function onChanged() { scrollTween.stop(); root.detached = false; list.contentY = list.originY }
    }
    // after a jump, once the rows are laid out: a last small correction to the exact middle
    Timer {
        id: settle
        interval: 80
        onTriggered: root.follow()
    }
    NumberAnimation {
        id: scrollTween
        target: list
        property: "contentY"
        duration: 550
        easing.type: Easing.OutCubic
        onFinished: {
            // rows can change size while the slide runs (the current line is larger in the panel)
            if (root.detached || Lyrics.currentLine < 0)
                return
            const y = root.centeredY(Lyrics.currentLine)
            if (!isNaN(y) && Math.abs(y - list.contentY) > 2)
                list.contentY = y
        }
    }
    onVisibleChanged: if (visible) { detached = false; scrollAnim.restart() }
    // a short delay, so the list has laid out its rows
    Timer {
        id: scrollAnim
        interval: 30
        onTriggered: root.follow()
    }

    ListView {
        id: list
        objectName: root.prefix + "List"
        anchors.fill: parent
        visible: Lyrics.status === "ready"
        clip: true
        model: Lyrics.lines
        boundsBehavior: Flickable.StopAtBounds
        onDraggingChanged: if (dragging) root.detached = true
        // blank space so the first and last lines can reach the middle
        header: Item { width: 1; height: list.height / 2 - 20 }
        footer: Item { width: 1; height: list.height / 2 - 20 }

        WheelScroll {
            view: list
            onScrolled: {
                scrollTween.stop()
                root.detached = true
            }
        }

        delegate: Item {
            id: line
            objectName: "lyricLine_" + index
            required property int index
            required property string text
            required property var words
            required property var romanWords // its part for each of `words`, when they have times
            required property string roman // the line in Latin letters, for lyrics in other scripts ("" = none)
            readonly property bool showRoman: Lyrics.romanize && roman.length > 0
            readonly property bool current: root.synced && index === Lyrics.currentLine
            // the current line is drawn word by word when the lyrics carry word timings
            readonly property bool wordSync: current && words.length > 0
            function litUp(parts) {
                const sung = String(root.sungColor), coming = String(root.comingColor)
                const now = Lyrics.currentWord
                let html = ""
                for (let i = 0; i < parts.length; ++i) {
                    const t = parts[i].replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
                    html += "<span style=\"color:" + (i <= now ? sung : coming) + "\">" + t + "</span>"
                }
                return html
            }
            readonly property string wordHtml: wordSync ? litUp(words.map(w => w.text)) : ""
            // the spelling follows along with the words
            readonly property bool romanSync: wordSync && showRoman && romanWords.length > 0
            readonly property bool past: root.synced && index < Lyrics.currentLine

            width: list.width
            height: texts.implicitHeight + (root.big ? 28 : 16)

            // fade towards the top and bottom edge of the box
            readonly property real fadeHeight: Math.max(1, Math.min(200, list.height * 0.28))
            readonly property real middle: y + height / 2 - list.contentY // distance from the top of the box
            readonly property real edge: Math.min(middle, list.height - middle) / fadeHeight
            opacity: root.fadeEdges ? Math.max(0, Math.min(1, edge)) * Math.max(0, Math.min(1, edge)) * (3 - 2 * Math.max(0, Math.min(1, edge))) : 1

            Column {
                id: texts
                anchors {
                    left: parent.left
                    right: parent.right
                    leftMargin: 14
                    rightMargin: 14
                    verticalCenter: parent.verticalCenter
                }
                spacing: root.big ? 4 : 2

            Label {
                id: label
                width: parent.width
                text: line.wordSync ? line.wordHtml : (line.text.length > 0 ? line.text : "♪")
                textFormat: line.wordSync ? Text.RichText : Text.PlainText
                wrapMode: Text.Wrap
                color: line.current ? root.currentColor : root.synced ? (line.past ? root.pastColor : root.otherColor) : root.otherColor
                font.pixelSize: root.big ? 38 : (line.current ? 22 : 18)
                font.weight: root.big ? Font.Bold : (line.current ? Font.Medium : Font.Normal)
                Behavior on color {
                    ColorAnimation { duration: 180 }
                }
            }
            // under the line, smaller: how it is read
            Label {
                objectName: "lyricRoman_" + line.index
                width: parent.width
                visible: line.showRoman
                text: line.romanSync ? line.litUp(line.romanWords) : line.roman
                textFormat: line.romanSync ? Text.RichText : Text.PlainText
                wrapMode: Text.Wrap
                color: label.color
                opacity: line.current ? 0.8 : 0.75
                font.pixelSize: root.big ? 22 : (line.current ? 15 : 13)
                font.weight: line.current ? Font.Medium : Font.Normal
            }
            }
            HoverHandler {
                enabled: root.synced
                cursorShape: Qt.PointingHandCursor
            }
            TapHandler {
                enabled: root.synced
                onTapped: Lyrics.seekToLine(line.index)
                onLongPressed: if (line.showRoman) root.romanRequested(line.index)
            }
            // right click: fix how the line is spelled
            TapHandler {
                enabled: line.showRoman
                acceptedButtons: Qt.RightButton
                onTapped: root.romanRequested(line.index)
            }
        }
    }

    // back to the line that is playing, after scrolling away
    PillButton {
        objectName: root.prefix + "Resync"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 12
        visible: root.detached && root.synced && Lyrics.status === "ready"
        icon: "refresh"
        text: qsTr("Resync")
        onClicked: {
            root.detached = false
            list.positionViewAtIndex(Math.max(0, Lyrics.currentLine), ListView.Center)
        }
    }

    // everything that is not "ready"
    ColumnLayout {
        anchors.centerIn: parent
        width: parent.width - 40
        visible: Lyrics.status !== "ready"
        spacing: 10

        Icon {
            Layout.alignment: Qt.AlignHCenter
            name: "lyrics"
            color: root.mutedColor
            size: root.big ? 64 : 48
        }
        Label {
            objectName: root.prefix + "Status"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: root.mainColor
            font.pixelSize: root.big ? 24 : 17
            font.weight: Font.Medium
            text: Lyrics.status === "idle" ? qsTr("Nothing is playing")
                : Lyrics.status === "loading" ? qsTr("Looking for lyrics…")
                : Lyrics.status === "instrumental" ? qsTr("Instrumental")
                : Lyrics.status === "offline" ? qsTr("Couldn't reach LRCLIB")
                : qsTr("No lyrics found")
        }
        Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            color: root.mutedColor
            font.pixelSize: root.big ? 16 : 13
            visible: text.length > 0
            text: Lyrics.status === "none"
                  ? (Lyrics.onlineEnabled ? qsTr("Put a .lrc file next to the song, or embed lyrics in its tags.")
                                          : qsTr("Put a .lrc file next to the song, embed lyrics in its tags, or turn on the LRCLIB lookup in the lyrics panel."))
                : Lyrics.status === "offline" ? qsTr("Check your connection and try again.")
                : ""
        }
        PillButton {
            objectName: root.prefix + "Instrumental"
            Layout.alignment: Qt.AlignHCenter
            // library.instrumentalRevision: re-ask when the mark changes
            readonly property bool marked: Library.instrumentalRevision >= 0 && Library.isInstrumental(Player.currentId)
            visible: Lyrics.status === "none" || Lyrics.status === "offline" || (Lyrics.status === "instrumental" && marked)
            filled: false
            text: marked ? qsTr("Not instrumental") : qsTr("Mark as instrumental")
            onClicked: Library.setInstrumental([Player.currentId], !marked)
        }
        PillButton {
            objectName: root.prefix + "Retry"
            Layout.alignment: Qt.AlignHCenter
            visible: Lyrics.status === "offline"
            filled: false
            text: qsTr("Try again")
            onClicked: Lyrics.retry()
        }
    }
}

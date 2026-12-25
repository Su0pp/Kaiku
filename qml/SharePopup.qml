import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts

// A picture to pass on (ShareCard): shows it, lets you pick its shape and, for lyrics, the lines, and then copies,
// saves or shares it.
//
//   sharePopup.openYear(info, "May 2026")     sharePopup.openLyrics()
Popup {
    id: root

    property var app
    readonly property int maxLines: 8
    property var picked: ({})          // for lyrics: row -> its text
    readonly property var rows: Object.keys(picked).map(Number).sort((a, b) => a - b)
    readonly property bool isLyrics: card.kind === "lyrics"
    readonly property bool phone: !!app && app.compact
    readonly property bool sideways: phone && parent && parent.width > parent.height
    readonly property bool sideBySide: !phone || sideways
    property bool busy: false

    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: true
    focus: true
    width: Math.min(isLyrics && sideBySide ? 760 : 420, parent.width - (phone ? 24 : 48))
    height: Math.min(phone ? 820 : 680, parent.height - (phone ? 48 : 48))
    padding: phone ? 18 : 28
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    Overlay.modal: Rectangle {
        color: Theme.alpha("#000000", 0.55)
    }
    background: Rectangle {
        radius: Theme.radiusL
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    function openYear(info, period) {
        card.kind = "year"
        card.info = info
        card.period = period
        open()
    }
    function openLyrics() {
        card.kind = "lyrics"
        card.title = player.title
        card.artist = player.artist
        card.trackId = player.currentHasCover ? player.currentId : 0
        picked = ({})
        // the line being sung and the ones after it, else the first ones
        const from = Math.max(0, lyrics.currentLine)
        const next = {}
        for (let i = from, n = 0; i < linesList.count && n < 4; ++i) {
            const t = lyrics.lines.text(i).trim()
            if (t.length === 0) continue
            next[i] = t
            ++n
        }
        picked = next
        open()
        linesList.positionViewAtIndex(from, ListView.Beginning)
    }
    function toggle(row, text) {
        const next = Object.assign({}, picked)
        if (next[row] !== undefined) delete next[row]
        else if (rows.length < maxLines) next[row] = text.trim()
        picked = next
    }
    readonly property string fileName: isLyrics ? card.artist + " - " + card.title : "Kaiku " + card.period

    // Draws the card into a file and calls done(path).
    function draw(done) {
        busy = true
        const path = platform.pictureFile(fileName)
        const ok = card.grabToImage(result => {
            busy = false
            if (result.saveToFile(path)) {
                close() // (messages show behind an open window)
                done(path)
            }
            else app.notify(qsTr("The picture could not be made"))
        }, Qt.size(card.width * 3, card.height * 3))
        if (!ok) {
            busy = false
            app.notify(qsTr("The picture could not be made"))
        }
    }

    // the desktop's way to save
    FileDialog {
        id: saveDialog
        title: qsTr("Save picture")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "png"
        nameFilters: [qsTr("PNG picture (*.png)")]
        onAccepted: {
            const to = selectedFile
            root.busy = true
            card.grabToImage(result => {
                root.busy = false
                root.app.notify(result.saveToFile(to) ? qsTr("Picture saved") : qsTr("The picture could not be saved there"))
                root.close()
            }, Qt.size(card.width * 3, card.height * 3))
        }
    }

    contentItem: ColumnLayout {
        spacing: 14

        Label {
            Layout.fillWidth: true
            visible: !root.sideways
            text: root.isLyrics ? qsTr("Share lyrics") : qsTr("Share %1").arg(card.period)
            color: Theme.text
            font.pixelSize: root.phone ? 20 : 22
            font.weight: Font.Medium
            elide: Text.ElideRight
        }
        // the picture and, for lyrics, the lines beside or below it. (Placed by hand: a layout does not notice what comes
        // and goes while the window is closed, Qt 6.4.)
        Item {
            id: middle
            Layout.fillWidth: true
            Layout.fillHeight: true

            // the picture, as large as there is room for
            Item {
                id: stage
                objectName: "shareStage"
                width: root.isLyrics && root.sideBySide ? (middle.width - 24) / 2 : middle.width
                height: root.isLyrics && !root.sideBySide ? (middle.height - 12) * 0.57 : middle.height
                clip: true
                ShareCard {
                    id: card
                    objectName: "shareCard"
                    lines: root.rows.map(r => root.picked[r])
                    scale: Math.max(0.05, Math.min(stage.width / width, stage.height / height, 1.2))
                    x: (stage.width - width) / 2
                    y: (stage.height - height) / 2
                }
            }
            Item {
                visible: root.isLyrics
                x: root.sideBySide ? stage.width + 24 : 0
                y: root.sideBySide ? 0 : stage.height + 12
                width: middle.width - x
                height: middle.height - y
                Label {
                    id: linesHint
                    width: parent.width
                    text: root.rows.length >= root.maxLines ? qsTr("%1 lines, that is all that fits").arg(root.maxLines) : qsTr("Pick the lines")
                    color: Theme.textMuted
                    font.pixelSize: 13
                }
                ListView {
                    id: linesList
                    objectName: "shareLines"
                    anchors.fill: parent
                    anchors.topMargin: linesHint.height + 6
                    clip: true
                    spacing: 2
                    boundsBehavior: Flickable.StopAtBounds
                    model: lyrics.lines
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                    WheelScroll { view: linesList }
                    delegate: Rectangle {
                        id: lineRow
                        required property int index
                        required property string text
                        readonly property bool on: root.picked[index] !== undefined
                        objectName: "shareLine_" + index
                        visible: text.trim().length > 0
                        width: linesList.width - 10
                        height: visible ? lineText.implicitHeight + 16 : 0
                        radius: 12
                        color: on ? Theme.primaryContainer : lineArea.containsMouse ? Theme.cardHigh : "transparent"
                        Label {
                            id: lineText
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.margins: 12
                            anchors.verticalCenter: parent.verticalCenter
                            text: lineRow.text
                            color: lineRow.on ? Theme.text : Theme.textDim
                            font.pixelSize: 14
                            wrapMode: Text.Wrap
                        }
                        MouseArea {
                            id: lineArea
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.toggle(lineRow.index, lineRow.text)
                        }
                    }
                }
            }
        }

        // shape on the left, what to do with it on the right
        Flow {
            Layout.fillWidth: true
            spacing: 8
            Repeater {
                model: [{tall: false, label: qsTr("Post")}, {tall: true, label: qsTr("Story")}]
                delegate: Rectangle {
                    id: shape
                    required property var modelData
                    readonly property bool selected: card.tall === modelData.tall
                    objectName: modelData.tall ? "shareStory" : "sharePost"
                    width: shapeLabel.implicitWidth + 24
                    height: 40
                    radius: 20
                    color: selected ? Theme.primaryContainer : Theme.cardHigh
                    Label {
                        id: shapeLabel
                        anchors.centerIn: parent
                        text: shape.modelData.label
                        color: shape.selected ? Theme.text : Theme.textDim
                        font.pixelSize: 14
                    }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: card.tall = shape.modelData.tall
                    }
                }
            }
            PillButton {
                objectName: "shareCopy"
                visible: !platform.isAndroid
                implicitHeight: 40
                filled: false
                icon: "copy"
                text: qsTr("Copy")
                enabled: !root.busy && (!root.isLyrics || root.rows.length > 0)
                onClicked: root.draw(path => root.app.notify(platform.copyPicture(path) ? qsTr("Picture copied") : qsTr("The picture could not be copied")))
            }
            PillButton {
                objectName: "shareSave"
                implicitHeight: 40
                filled: !platform.isAndroid
                icon: "download"
                text: qsTr("Save")
                enabled: !root.busy && (!root.isLyrics || root.rows.length > 0)
                onClicked: {
                    if (platform.isAndroid) {
                        root.draw(path => {
                            const to = platform.keepPicture(path)
                            root.app.notify(to.length > 0 ? qsTr("Saved to Pictures/Kaiku") : qsTr("The picture could not be saved"))
                        })
                    } else {
                        saveDialog.currentFile = library.suggestedFile("pictures", root.fileName.replace(/[\\/:*?"<>|]/g, "_") + ".png")
                        saveDialog.open()
                    }
                }
            }
            PillButton {
                objectName: "shareSend"
                visible: platform.isAndroid
                implicitHeight: 40
                icon: "share"
                text: qsTr("Share")
                enabled: !root.busy && (!root.isLyrics || root.rows.length > 0)
                onClicked: root.draw(path => platform.shareFiles([path]))
            }
        }
    }
}

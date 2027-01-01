import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Lyrics of the playing song, on the right of the window. For synced lyrics
// the current line is highlighted and kept in the middle; clicking a line
// seeks to it. Scrolling away stops it following until you press Resync.
Rectangle {
    id: root

    signal closeRequested
    signal pictureRequested
    signal editRequested
    signal publishRequested
    signal romanRequested(int line)

    readonly property alias list: lyricList.list
    readonly property bool synced: Lyrics.synced
    property string notice: ""   // result of the save button

    color: Theme.surface
    radius: Theme.radiusL
    clip: true

    Connections {
        target: Lyrics
        function onChanged() { root.notice = "" }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 12
        anchors.topMargin: 16
        spacing: 6

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: qsTr("Lyrics")
                color: Theme.text
                font.pixelSize: 22
                font.weight: Font.Medium
            }
            PillButton {
                objectName: "saveLrc"
                implicitHeight: 38
                filled: false
                visible: Lyrics.canSave
                text: Lyrics.saveFormat === "lyricsfile" ? qsTr("Save as Lyricsfile") : qsTr("Save as .lrc")
                onClicked: {
                    const err = Lyrics.saveToFile()
                    root.notice = err.length > 0 ? err : qsTr("Saved next to the song.")
                }
            }
            IconButton { // some lines as a picture
                objectName: "lyricsPicture"
                implicitWidth: 40
                implicitHeight: 40
                icon: "image"
                visible: Lyrics.status === "ready"
                onClicked: root.pictureRequested()
            }
            IconButton {
                objectName: "lyricsEdit"
                implicitWidth: 40
                implicitHeight: 40
                icon: "edit"
                enabled: Lyrics.canEdit
                onClicked: root.editRequested()
            }
            IconButton {
                objectName: "lyricsClose"
                implicitWidth: 40
                implicitHeight: 40
                icon: "close"
                onClicked: root.closeRequested()
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            visible: Player.hasCurrent
            text: Player.title
            color: Theme.textDim
            font.pixelSize: 14
            elide: Text.ElideRight
        }

        // giving the song's own lyrics back to LRCLIB
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            visible: Lyrics.canPublish || Lyrics.publishState !== "idle"
            spacing: 10

            PillButton {
                objectName: "lyricsPublish"
                implicitHeight: 34
                filled: false
                visible: Lyrics.canPublish
                enabled: Lyrics.publishState !== "working"
                text: Lyrics.publishState === "working" ? qsTr("Submitting…") : qsTr("Submit to LRCLIB")
                onClicked: root.publishRequested()
            }
            Label {
                objectName: "lyricsPublishMessage"
                Layout.fillWidth: true
                visible: Lyrics.publishState !== "idle"
                text: Lyrics.publishMessage
                color: Lyrics.publishState === "failed" ? Theme.error : Theme.textDim
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
        }

        LyricsList {
            id: lyricList
            onRomanRequested: line => root.romanRequested(line)
            Layout.fillWidth: true
            Layout.fillHeight: true
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            visible: Lyrics.status === "ready" || root.notice.length > 0
            text: root.notice.length > 0 ? root.notice
                : (Lyrics.source === "lrclib" ? qsTr("From LRCLIB") : Lyrics.source === "lyricsfile" ? qsTr("From a Lyricsfile") : Lyrics.source === "lrc" ? qsTr("From a .lrc file") : qsTr("From the song's tags"))
                  + (Lyrics.synced ? "" : qsTr(" · not synced"))
            color: Theme.textMuted
            font.pixelSize: 12
            elide: Text.ElideRight
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            spacing: 10

            Label {
                Layout.fillWidth: true
                text: qsTr("Fetch missing lyrics from LRCLIB")
                color: Theme.textDim
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
            Switch {
                id: onlineSwitch
                objectName: "lyricsOnline"
                checked: Lyrics.onlineEnabled
                onToggled: Lyrics.onlineEnabled = checked
                implicitWidth: 52
                implicitHeight: 32
                indicator: Rectangle {
                    x: onlineSwitch.leftPadding
                    y: (parent.height - height) / 2
                    width: 52
                    height: 32
                    radius: 16
                    color: onlineSwitch.checked ? Theme.primary : Theme.cardHigh
                    border.color: onlineSwitch.checked ? Theme.primary : Theme.outline
                    border.width: 2
                    Rectangle {
                        width: onlineSwitch.checked ? 24 : 16
                        height: width
                        radius: width / 2
                        anchors.verticalCenter: parent.verticalCenter
                        x: onlineSwitch.checked ? parent.width - width - 4 : 8
                        color: onlineSwitch.checked ? Theme.textOnPrimary : Theme.textMuted
                        Behavior on x { NumberAnimation { duration: 120 } }
                        Behavior on width { NumberAnimation { duration: 120 } }
                    }
                }
                contentItem: Item {}
            }
        }

        // only for songs in other scripts: their Latin spelling under each line
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            spacing: 10
            visible: Lyrics.hasRomanization && Lyrics.status === "ready"

            Label {
                Layout.fillWidth: true
                text: qsTr("Show in Latin letters")
                color: Theme.textDim
                font.pixelSize: 13
                wrapMode: Text.Wrap
            }
            IconButton {
                objectName: "lyricsFixRoman"
                implicitWidth: 36
                implicitHeight: 36
                icon: "edit"
                visible: Lyrics.romanize
                onClicked: root.romanRequested(Lyrics.currentLine)
            }
            ToggleSwitch {
                objectName: "lyricsRomanize"
                checked: Lyrics.romanize
                onToggled: Lyrics.romanize = checked
            }
        }
    }
}

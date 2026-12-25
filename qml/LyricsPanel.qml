import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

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
    readonly property bool synced: lyrics.synced
    property string notice: ""   // result of the save button

    color: Theme.surface
    radius: Theme.radiusL
    clip: true

    Connections {
        target: lyrics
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
                visible: lyrics.canSave
                text: lyrics.saveFormat === "lyricsfile" ? qsTr("Save as Lyricsfile") : qsTr("Save as .lrc")
                onClicked: {
                    const err = lyrics.saveToFile()
                    root.notice = err.length > 0 ? err : qsTr("Saved next to the song.")
                }
            }
            IconButton { // some lines as a picture
                objectName: "lyricsPicture"
                implicitWidth: 40
                implicitHeight: 40
                icon: "image"
                visible: lyrics.status === "ready"
                onClicked: root.pictureRequested()
            }
            IconButton {
                objectName: "lyricsEdit"
                implicitWidth: 40
                implicitHeight: 40
                icon: "edit"
                enabled: lyrics.canEdit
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
            visible: player.hasCurrent
            text: player.title
            color: Theme.textDim
            font.pixelSize: 14
            elide: Text.ElideRight
        }

        // giving the song's own lyrics back to LRCLIB
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 8
            visible: lyrics.canPublish || lyrics.publishState !== "idle"
            spacing: 10

            PillButton {
                objectName: "lyricsPublish"
                implicitHeight: 34
                filled: false
                visible: lyrics.canPublish
                enabled: lyrics.publishState !== "working"
                text: lyrics.publishState === "working" ? qsTr("Submitting…") : qsTr("Submit to LRCLIB")
                onClicked: root.publishRequested()
            }
            Label {
                objectName: "lyricsPublishMessage"
                Layout.fillWidth: true
                visible: lyrics.publishState !== "idle"
                text: lyrics.publishMessage
                color: lyrics.publishState === "failed" ? Theme.error : Theme.textDim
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
            visible: lyrics.status === "ready" || root.notice.length > 0
            text: root.notice.length > 0 ? root.notice
                : (lyrics.source === "lrclib" ? qsTr("From LRCLIB") : lyrics.source === "lyricsfile" ? qsTr("From a Lyricsfile") : lyrics.source === "lrc" ? qsTr("From a .lrc file") : qsTr("From the song's tags"))
                  + (lyrics.synced ? "" : qsTr(" · not synced"))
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
                checked: lyrics.onlineEnabled
                onToggled: lyrics.onlineEnabled = checked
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
            visible: lyrics.hasRomanization && lyrics.status === "ready"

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
                visible: lyrics.romanize
                onClicked: root.romanRequested(lyrics.currentLine)
            }
            ToggleSwitch {
                objectName: "lyricsRomanize"
                checked: lyrics.romanize
                onToggled: lyrics.romanize = checked
            }
        }
    }
}

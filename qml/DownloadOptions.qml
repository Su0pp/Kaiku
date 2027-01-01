import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// The yt-dlp options Kaiku offers: where to save, the audio format, and what gets
// written into / next to the file.
Popup {
    id: root

    readonly property var formats: [
        {key: "mp3", label: "MP3"}, {key: "m4a", label: "M4A"}, {key: "opus", label: "Opus"},
        {key: "flac", label: "FLAC"}, {key: "vorbis", label: "Vorbis"}, {key: "aac", label: "AAC"},
        {key: "wav", label: "WAV"}, {key: "alac", label: "ALAC"}, {key: "best", label: qsTr("Best (no conversion)")}
    ]

    parent: Overlay.overlay
    padding: 20
    width: Math.min(400, parent.width - 32)
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside

    background: Rectangle {
        radius: 24
        color: Theme.card
        border.color: Theme.outline
        border.width: 1
    }

    function openAt(item) {
        const p = item.mapToItem(Overlay.overlay, item.width, item.height + 8)
        x = Math.max(8, Math.min(p.x - width, Overlay.overlay.width - width - 8))
        y = Math.max(8, Math.min(p.y, Overlay.overlay.height - implicitHeight - 8))
        open()
    }

    FilePicker {
        id: folderDialog
        kind: "folder"
        title: qsTr("Choose where downloads are saved")
        folder: "file://" + Downloader.outputDir
        onAccepted: Downloader.setOutputUrl(selected)
    }

    contentItem: ColumnLayout {
        spacing: 14

        Label {
            text: qsTr("Download options")
            color: Theme.text
            font.pixelSize: 18
            font.weight: Font.Medium
        }

        // ---- output directory --------------------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            Label {
                text: qsTr("Output directory")
                color: Theme.textDim
                font.pixelSize: 13
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: 44
                    radius: 22
                    color: Theme.cardHigh
                    Label {
                        objectName: "outputDirLabel"
                        anchors {
                            fill: parent
                            leftMargin: 16
                            rightMargin: 16
                        }
                        verticalAlignment: Text.AlignVCenter
                        text: Library.shownPath(Downloader.outputDir)
                        color: Theme.text
                        font.pixelSize: 13
                        elide: Text.ElideMiddle
                    }
                }
                PillButton {
                    objectName: "outputDirChange"
                    icon: "folder"
                    text: qsTr("Change")
                    filled: false
                    onClicked: folderDialog.open()
                }
            }
        }

        // ---- audio format ------------------------------------------------------
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                text: qsTr("Audio format")
                color: Theme.textDim
                font.pixelSize: 13
            }
            Flow {
                Layout.fillWidth: true
                spacing: 8
                Repeater {
                    model: root.formats
                    delegate: Rectangle {
                        id: chip
                        required property var modelData
                        readonly property bool selected: Downloader.audioFormat === modelData.key
                        objectName: "format_" + modelData.key
                        width: chipLabel.implicitWidth + 28
                        height: 36
                        radius: 18
                        color: selected ? Theme.primaryContainer : Theme.cardHigh
                        border.color: selected ? Theme.primary : "transparent"
                        border.width: 1
                        Label {
                            id: chipLabel
                            anchors.centerIn: parent
                            text: chip.modelData.label
                            color: chip.selected ? Theme.text : Theme.textDim
                            font.pixelSize: 13
                            font.weight: chip.selected ? Font.Medium : Font.Normal
                        }
                        MouseArea {
                            anchors.fill: parent
                            cursorShape: Qt.PointingHandCursor
                            onClicked: Downloader.audioFormat = chip.modelData.key
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Theme.outline
        }

        // ---- switches ----------------------------------------------------------
        Repeater {
            model: [
                {name: "embedMetadata", label: qsTr("Embed metadata"),
                 hint: qsTr("Write the title, artist and album into the file's tags")},
                {name: "embedThumbnail", label: qsTr("Embed thumbnail"),
                 hint: qsTr("Put the cover picture inside the file")},
                {name: "writeThumbnail", label: qsTr("Write thumbnail"),
                 hint: qsTr("Also save the picture as a separate image file")}
            ]
            delegate: RowLayout {
                id: optionRow
                required property var modelData
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 1
                    Label {
                        text: optionRow.modelData.label
                        color: Theme.text
                        font.pixelSize: 15
                    }
                    Label {
                        Layout.fillWidth: true
                        text: optionRow.modelData.hint
                        color: Theme.textMuted
                        font.pixelSize: 12
                        wrapMode: Text.Wrap
                    }
                }
                ToggleSwitch {
                    objectName: "option_" + optionRow.modelData.name
                    checked: Downloader[optionRow.modelData.name]
                    onToggled: Downloader[optionRow.modelData.name] = checked
                }
            }
        }
    }
}

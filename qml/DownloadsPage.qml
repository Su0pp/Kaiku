import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// Paste a link, and yt-dlp saves its audio. The list shows what was downloaded.
Item {
    id: root

    property var app
    readonly property alias list: list
    property bool badLink: false
    // is the download folder one of the library's folders (or inside one)?
    readonly property bool inLibrary: { Library.folders; return Library.coversFolder(Downloader.outputDir) }

    function submit() {
        const n = Downloader.add(linkField.text)
        badLink = n === 0 && linkField.text.trim().length > 0
        if (n > 0)
            linkField.text = ""
    }
    onVisibleChanged: if (visible) Downloader.check()
    Component.onCompleted: if (visible) Downloader.check()

    ColumnLayout {
        anchors.fill: parent
        spacing: 12

        // ---- the link bar ----------------------------------------------------------
        RowLayout {
            Layout.fillWidth: true
            spacing: 10

            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 56
                radius: 28
                color: Theme.card
                border.color: root.badLink ? Theme.error : linkField.activeFocus ? Theme.primary : "transparent"
                border.width: 2

                RowLayout {
                    anchors {
                        fill: parent
                        leftMargin: 20
                        rightMargin: 8
                    }
                    spacing: 12
                    Icon {
                        name: "link"
                        size: 22
                        color: Theme.textMuted
                    }
                    TextField {
                        id: linkField
                        objectName: "linkField"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        enabled: Downloader.available
                        placeholderText: Downloader.available ? (Platform.isMobile ? qsTr("Paste a link") : qsTr("Paste a link to a song or video, then press Enter"))
                                                              : qsTr("yt-dlp is not installed")
                        placeholderTextColor: Theme.textMuted
                        color: Theme.text
                        selectByMouse: true
                        font.pixelSize: 15
                        background: null
                        onTextChanged: root.badLink = false
                        onAccepted: root.submit()
                    }
                    IconButton {
                        objectName: "linkClear"
                        implicitWidth: 36
                        implicitHeight: 36
                        visible: linkField.text.length > 0
                        icon: "close"
                        iconSize: 18
                        onClicked: linkField.text = ""
                    }
                }
            }
            PillButton {
                objectName: "downloadButton"
                implicitHeight: 56
                icon: "download"
                text: Platform.isMobile ? "" : qsTr("Download")
                enabled: Downloader.available && linkField.text.trim().length > 0
                onClicked: root.submit()
            }
        }

        Label {
            visible: root.badLink
            Layout.leftMargin: 20
            text: qsTr("That does not look like a link. It has to start with http:// or https://")
            color: Theme.error
            font.pixelSize: 13
        }

        // ---- notices ------------------------------------------------------------------
        Rectangle {
            objectName: "noYtDlp"
            visible: !Downloader.available
            Layout.fillWidth: true
            implicitHeight: noToolRow.implicitHeight + 28
            radius: Theme.radiusM
            color: Theme.alpha(Theme.error, 0.12)
            RowLayout {
                id: noToolRow
                anchors {
                    fill: parent
                    margins: 14
                }
                spacing: 12
                Icon {
                    name: "warning"
                    color: Theme.error
                    size: 24
                }
                Label {
                    Layout.fillWidth: true
                    text: Downloader.toolProblem.length > 0
                          ? qsTr("yt-dlp is not part of this build of Kaiku: %1").arg(Downloader.toolProblem)
                          : qsTr("yt-dlp was not found. Install it (for example with your package manager, or “pip install yt-dlp”) and Kaiku will pick it up.")
                    color: Theme.text
                    font.pixelSize: 14
                    wrapMode: Text.Wrap
                }
                PillButton {
                    objectName: "checkAgain"
                    text: qsTr("Check again")
                    filled: false
                    onClicked: Downloader.check()
                }
            }
        }
        Rectangle {
            objectName: "noFfmpeg"
            visible: Downloader.available && !Downloader.ffmpegAvailable
            Layout.fillWidth: true
            implicitHeight: noFfmpegRow.implicitHeight + 28
            radius: Theme.radiusM
            color: Theme.alpha(Theme.tertiary, 0.14)
            RowLayout {
                id: noFfmpegRow
                anchors {
                    fill: parent
                    margins: 14
                }
                spacing: 12
                Icon {
                    name: "warning"
                    color: Theme.tertiary
                    size: 24
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("ffmpeg was not found. yt-dlp needs it to convert audio and to add tags and pictures, so downloads will probably fail.")
                    color: Theme.text
                    font.pixelSize: 14
                    wrapMode: Text.Wrap
                }
            }
        }
        // Android and Flatpak: yt-dlp comes with Kaiku; sites change, so the newest release can be fetched
        Rectangle {
            objectName: "ytdlpUpdate"
            visible: Downloader.available && Downloader.canUpdate
            Layout.fillWidth: true
            implicitHeight: updateRow.implicitHeight + 20
            radius: Theme.radiusM
            color: Theme.card
            RowLayout {
                id: updateRow
                anchors {
                    fill: parent
                    margins: 10
                    leftMargin: 14
                }
                spacing: 12
                Label {
                    Layout.fillWidth: true
                    text: qsTr("A download that stops working usually means yt-dlp is out of date.")
                    color: Theme.textDim
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                }
                PillButton {
                    objectName: "updateYtDlp"
                    text: Downloader.updating ? qsTr("Updating…") : qsTr("Update yt-dlp")
                    filled: false
                    enabled: !Downloader.updating
                    onClicked: Downloader.updateTool()
                }
            }
        }
        Connections {
            target: Downloader
            function onUpdateFinished(ok, message) {
                if (root.app)
                    root.app.notify(ok ? message : qsTr("Could not update yt-dlp: %1").arg(message))
            }
        }
        Rectangle {
            objectName: "notInLibrary"
            visible: Downloader.available && !root.inLibrary
            Layout.fillWidth: true
            implicitHeight: notInLibraryRow.implicitHeight + 28
            radius: Theme.radiusM
            color: Theme.card
            RowLayout {
                id: notInLibraryRow
                anchors {
                    fill: parent
                    margins: 14
                }
                spacing: 12
                Icon {
                    name: "folder"
                    color: Theme.textDim
                    size: 24
                }
                Label {
                    Layout.fillWidth: true
                    text: qsTr("Downloads are saved to %1, which is not one of your library folders, so they will not show up in Kaiku.").arg(Library.shownPath(Downloader.outputDir))
                    color: Theme.textDim
                    font.pixelSize: 14
                    wrapMode: Text.Wrap
                }
                PillButton {
                    objectName: "addToLibrary"
                    icon: "add"
                    text: qsTr("Add to library")
                    filled: false
                    onClicked: Library.addFolderPath(Downloader.outputDir)
                }
            }
        }

        // ---- the list -----------------------------------------------------------------
        RowLayout {
            visible: Downloader.count > 0
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Label {
                Layout.fillWidth: true
                text: Downloader.activeCount > 0 ? qsTr("%1 in progress").arg(Downloader.activeCount) : qsTr("Downloads")
                color: Theme.textDim
                font.pixelSize: 14
                font.weight: Font.Medium
            }
            PillButton {
                objectName: "clearFinished"
                implicitHeight: 36
                text: qsTr("Clear finished")
                filled: false
                enabled: Downloader.finishedCount > 0
                onClicked: Downloader.clearFinished()
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ListView {
                id: list
                objectName: "downloadList"
                anchors.fill: parent
                visible: count > 0
                clip: true
                model: Downloader
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                WheelScroll { view: list }
                delegate: DownloadRow {}
                footer: Item {
                    width: list.width
                    height: root.app ? root.app.barSpace : 12
                }
            }
            EmptyState {
                anchors.centerIn: parent
                visible: list.count === 0
                icon: "download"
                title: qsTr("No downloads yet")
                subtitle: qsTr("Paste a link above. The audio is saved to your download folder and added to the library.")
            }
        }
    }
}

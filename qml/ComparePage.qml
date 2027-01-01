import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Kaiku.Native

// What this device and a paired one lack of each other (libraryCompare = LibraryCompare). Opened with app.compareLibraries(id).
Item {
    id: root

    property var app
    readonly property bool phone: !!app && app.compact
    readonly property string side: LibraryCompare.side
    readonly property bool lyrics: side === "lyrics"
    readonly property string other: LibraryCompare.deviceName
    readonly property bool copying: DeviceSync.transfer.active === true

    Connections { // (not when the page is merely covered: the full-screen player would throw the result away)
        target: root.app
        function onSectionChanged() { if (root.app.section !== "compare") LibraryCompare.close() }
    }

    function sizeText(bytes) {
        return bytes >= 1e9 ? qsTr("%1 GB").arg((bytes / 1e9).toFixed(1)) : qsTr("%1 MB").arg(Math.max(bytes > 0 ? 1 : 0, Math.round(bytes / 1e6)))
    }

    Column {
        id: head
        x: 4
        width: Math.min(parent.width - 16, 820)
        spacing: 12

        Label {
            objectName: "compareMessage"
            width: parent.width
            wrapMode: Text.WordWrap
            color: Theme.textDim
            font.pixelSize: 14
            text: LibraryCompare.message.length > 0 ? LibraryCompare.message
                  : LibraryCompare.busy && !LibraryCompare.ready ? qsTr("Comparing with %1…").arg(root.other)
                  : !LibraryCompare.ready ? ""
                  : (LibraryCompare.shared === 1 ? qsTr("1 song is on both.") : qsTr("%1 songs are on both.").arg(LibraryCompare.shared))
                    + (LibraryCompare.busy ? " " + qsTr("Looking again…") : "")
        }
        // the sides
        Flow {
            width: parent.width
            visible: LibraryCompare.ready
            spacing: 6
            Repeater {
                model: ["there", "here", "lyrics"]
                delegate: Rectangle {
                    id: seg
                    required property string modelData
                    readonly property bool selected: root.side === modelData
                    readonly property int n: modelData === "there" ? LibraryCompare.thereSongs : modelData === "here" ? LibraryCompare.hereSongs
                                             : LibraryCompare.lyricsThere + LibraryCompare.lyricsHere
                    objectName: "compareSide_" + modelData
                    width: Math.min(segLabel.implicitWidth + 26, head.width)
                    height: 36
                    radius: 18
                    color: selected ? Theme.primaryContainer : segArea.containsMouse ? Theme.cardHigh : Theme.card
                    Label {
                        id: segLabel
                        anchors.centerIn: parent
                        width: Math.min(implicitWidth, head.width - 26)
                        elide: Text.ElideMiddle
                        text: (seg.modelData === "there" ? qsTr("Missing on %1").arg(root.other) : seg.modelData === "here" ? qsTr("Missing here") : qsTr("Lyrics")) + "  " + seg.n
                        color: seg.selected ? Theme.text : Theme.textDim
                        font.pixelSize: 13
                        font.weight: seg.selected ? Font.Medium : Font.Normal
                    }
                    MouseArea {
                        id: segArea
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: {
                            filterBox.text = ""
                            LibraryCompare.side = seg.modelData
                            list.positionViewAtBeginning()
                        }
                    }
                }
            }
        }
        Label {
            width: parent.width
            visible: LibraryCompare.ready && root.lyrics && list.count > 0
            wrapMode: Text.WordWrap
            color: Theme.textMuted
            font.pixelSize: 13
            text: qsTr("Songs that are on both, but have a .lrc or Lyricsfile file on one device only. Lyrics that were looked up and never saved do not count")
        }
        TextField {
            id: filterBox
            objectName: "compareFilter"
            width: parent.width
            height: 40
            visible: LibraryCompare.ready && !root.lyrics && (list.count > 0 || text.length > 0)
            placeholderText: qsTr("Search")
            color: Theme.text
            placeholderTextColor: Theme.textMuted
            font.pixelSize: 14
            leftPadding: 16
            selectByMouse: true
            inputMethodHints: Qt.ImhNoPredictiveText
            onTextChanged: LibraryCompare.filter = text
            background: Rectangle {
                radius: 20
                color: Theme.cardHigh
                border.width: 2
                border.color: filterBox.activeFocus ? Theme.primary : "transparent"
            }
        }
        Flow {
            width: parent.width
            spacing: 8
            PillButton {
                objectName: "compareAgain"
                visible: !LibraryCompare.busy
                filled: false
                icon: "refresh"
                text: LibraryCompare.ready ? qsTr("Look again") : qsTr("Try again")
                onClicked: LibraryCompare.refresh()
            }
            PillButton {
                objectName: "compareAll"
                visible: LibraryCompare.ready && !root.lyrics && !LibraryCompare.showHidden && list.count > 0
                filled: false
                text: LibraryCompare.allPicked ? qsTr("Pick none") : qsTr("Pick all")
                onClicked: LibraryCompare.pickAll(!LibraryCompare.allPicked)
            }
            PillButton {
                objectName: "compareConvert"
                visible: LibraryCompare.ready && !root.lyrics && !LibraryCompare.showHidden && list.count > 0
                filled: false
                icon: Converter.whenSending ? "check" : ""
                text: Converter.whenSending ? qsTr("Convert: %1").arg(Converter.summary) : qsTr("Convert")
                onClicked: {
                    Converter.whenSending = !Converter.whenSending
                    if (Converter.whenSending) Converter.check(true)
                }
            }
            PillButton {
                objectName: "compareHidden"
                visible: LibraryCompare.ready && (LibraryCompare.hiddenAlbums > 0 || LibraryCompare.showHidden)
                filled: false
                text: LibraryCompare.showHidden ? qsTr("Back to the others") : qsTr("Hidden (%1)").arg(LibraryCompare.hiddenAlbums)
                onClicked: LibraryCompare.showHidden = !LibraryCompare.showHidden
            }
            PillButton {
                objectName: "compareFill"
                visible: LibraryCompare.ready && root.lyrics && list.count > 0
                enabled: !root.copying
                icon: "refresh"
                text: qsTr("Copy the missing lyrics")
                onClicked: LibraryCompare.fillLyrics()
            }
        }
    }

    ListView {
        id: list
        objectName: "compareList"
        anchors {
            top: head.bottom
            topMargin: 12
            left: parent.left
            bottom: parent.bottom
        }
        width: Math.min(parent.width - (root.phone ? 0 : 12), 832)
        visible: LibraryCompare.ready
        clip: true
        spacing: 4
        boundsBehavior: Flickable.StopAtBounds
        bottomMargin: (root.app ? root.app.barSpace : 12) + (copyBar.visible ? copyBar.height + 12 : 0)
        model: root.visible ? LibraryCompare : null
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        WheelScroll { view: list }

        delegate: Rectangle {
            id: row
            required property int index
            required property string kind
            required property string title
            required property string subtitle
            required property string note
            required property int picked   // 0 none, 1 some, 2 all
            required property bool open
            required property var coverTrackId
            readonly property bool song: kind === "song"
            readonly property bool tickable: !root.lyrics && !LibraryCompare.showHidden
            objectName: "compareRow_" + title
            width: list.width - (root.phone ? 0 : 10)
            height: Math.max(song ? 52 : 64, texts.implicitHeight + 16)
            radius: Theme.radiusM
            color: rowArea.containsMouse && !root.phone ? Theme.cardHigh : song ? "transparent" : Theme.card

            MouseArea {
                id: rowArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: row.song && !row.tickable ? Qt.ArrowCursor : Qt.PointingHandCursor
                onClicked: {
                    if (!row.song) LibraryCompare.toggleOpen(row.index)
                    else if (row.tickable) LibraryCompare.togglePicked(row.index)
                }
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: row.song ? (root.phone ? 26 : 34) : 14
                anchors.rightMargin: 8
                spacing: 12
                Rectangle { // the tick
                    objectName: "compareTick"
                    visible: row.tickable
                    Layout.preferredWidth: 24
                    Layout.preferredHeight: 24
                    radius: 7
                    color: row.picked > 0 ? Theme.primary : "transparent"
                    border.width: 2
                    border.color: row.picked > 0 ? Theme.primary : Theme.textMuted
                    Icon {
                        anchors.centerIn: parent
                        visible: row.picked === 2
                        name: "check"
                        size: 18
                        color: Theme.textOnPrimary
                    }
                    Rectangle { // some of them
                        anchors.centerIn: parent
                        visible: row.picked === 1
                        width: 12
                        height: 3
                        radius: 1.5
                        color: Theme.textOnPrimary
                    }
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -12
                        cursorShape: Qt.PointingHandCursor
                        onClicked: LibraryCompare.togglePicked(row.index)
                    }
                }
                CoverImage {
                    visible: row.kind === "album"
                    Layout.preferredWidth: 44
                    Layout.preferredHeight: 44
                    trackId: row.kind === "album" ? row.coverTrackId : 0
                    pixels: 128
                    fallbackIcon: "album"
                }
                ColumnLayout {
                    id: texts
                    Layout.fillWidth: true
                    Layout.fillHeight: false
                    spacing: 1
                    Label {
                        Layout.fillWidth: true
                        text: row.title
                        color: Theme.text
                        font.pixelSize: row.song ? 14 : 15
                        font.weight: row.song ? Font.Normal : Font.Medium
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: row.subtitle
                        color: Theme.textMuted
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                    Label {
                        objectName: "compareNote"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: row.note
                        color: Theme.primary
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                    }
                }
                IconButton {
                    objectName: "compareHide"
                    visible: row.kind === "album"
                    implicitWidth: 36
                    implicitHeight: 36
                    icon: LibraryCompare.showHidden ? "eye" : "eyeOff"
                    iconSize: 20
                    onClicked: LibraryCompare.toggleHidden(row.index)
                }
                Icon {
                    visible: !row.song
                    Layout.rightMargin: 6
                    name: "chevronRight"
                    rotation: row.open ? 90 : 0
                    size: 22
                    color: Theme.textMuted
                }
            }
        }
    }
    Label {
        objectName: "compareEmpty"
        anchors.horizontalCenter: list.horizontalCenter
        y: list.y + 60
        width: list.width - 40
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        visible: list.visible && list.count === 0
        text: filterBox.text.length > 0 ? qsTr("Nothing here.")
              : root.lyrics ? qsTr("Every lyrics file is on both devices.")
              : LibraryCompare.hiddenAlbums > 0 ? qsTr("Only hidden albums are missing.")
              : root.side === "here" ? qsTr("Everything on %1 is here too.").arg(root.other) : qsTr("%1 has every song.").arg(root.other)
        color: Theme.textMuted
        font.pixelSize: 15
    }

    // what is picked, and the button that copies it
    Rectangle {
        id: copyBar
        objectName: "compareBar"
        visible: LibraryCompare.ready && (LibraryCompare.picked > 0 || root.copying)
        anchors {
            left: list.left
            right: list.right
            rightMargin: root.phone ? 0 : 10
            bottom: parent.bottom
            bottomMargin: root.app ? root.app.barSpace : 12
        }
        height: 64
        radius: 32
        color: Theme.cardHigh
        border.width: 1
        border.color: Theme.outline
        MouseArea { anchors.fill: parent } // not through to the list
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 24
            anchors.rightMargin: 10
            spacing: 10
            Label {
                objectName: "comparePicked"
                Layout.fillWidth: true
                text: root.copying ? (DeviceSync.transfer.started ? qsTr("%1 of %2 songs").arg(DeviceSync.transfer.songsDone).arg(DeviceSync.transfer.songs) : qsTr("Asking %1…").arg(root.other))
                                   : Theme.songs(LibraryCompare.picked) + " · " + root.sizeText(Converter.whenSending || Converter.summary.length > 0 ? LibraryCompare.pickedBytes : 0)
                color: Theme.text
                font.pixelSize: 14
                elide: Text.ElideRight
            }
            PillButton {
                objectName: "compareStop"
                visible: root.copying
                filled: false
                text: qsTr("Stop")
                onClicked: DeviceSync.stopTransfer()
            }
            PillButton {
                objectName: "compareCopy"
                visible: !root.copying
                icon: root.side === "here" ? "download" : "send"
                text: root.side === "here" ? qsTr("Get") : qsTr("Send")
                onClicked: LibraryCompare.copyPicked()
            }
        }
    }
}

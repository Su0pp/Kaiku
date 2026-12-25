import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The whole library on MusicBrainz, album by album (bulkMatcher = BulkMatcher). Tapping an album opens the usual
// comparison (MatchPopup) with the release that was found.
Item {
    id: root

    property var app
    readonly property bool phone: !!app && app.compact
    readonly property bool started: bulkMatcher.done > 0 || bulkMatcher.running

    onVisibleChanged: if (visible && !bulkMatcher.running) bulkMatcher.refresh()
    Component.onCompleted: if (visible) bulkMatcher.refresh()

    function search() {
        if (started) { // was asked before
            bulkMatcher.start()
            return
        }
        const min = Math.max(1, Math.round(bulkMatcher.total * 2.4 / 60))
        app.dialog.confirm(qsTr("Look up %1 albums on MusicBrainz?").arg(bulkMatcher.total),
                           qsTr("The artist, album and song titles of your unmatched songs are sent to musicbrainz.org, one album at a time. It allows one question a second, so this takes about %1 minutes; you can go on using Kaiku, and stop and continue whenever you like. Nothing is written into your files until you press “Write tags”.").arg(min),
                           qsTr("Start"), false, () => bulkMatcher.start())
    }

    ColumnLayout {
        id: head
        x: 4
        width: Math.min(parent.width - 16, 820)
        spacing: 12

        Label {
            objectName: "matchMessage"
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textDim
            font.pixelSize: 14
            text: bulkMatcher.total === 0 ? qsTr("Every song remembers its MusicBrainz release.")
                  : bulkMatcher.writing ? qsTr("Writing tags…")
                  : bulkMatcher.running ? qsTr("%1 of %2 albums, about %3 min left").arg(bulkMatcher.done).arg(bulkMatcher.total).arg(bulkMatcher.minutesLeft)
                  : bulkMatcher.message.length > 0 ? bulkMatcher.message
                  : root.started ? qsTr("%1 of %2 albums have an answer.").arg(bulkMatcher.done).arg(bulkMatcher.total)
                  : qsTr("%1 albums and single songs are not matched yet. Clear matches get a tick by themselves, doubtful ones are for you to look at.").arg(bulkMatcher.total)
        }
        Rectangle { // how far the search is
            Layout.fillWidth: true
            visible: root.started && bulkMatcher.total > 0 && bulkMatcher.done < bulkMatcher.total
            implicitHeight: 6
            radius: 3
            color: Theme.cardHigh
            Rectangle {
                width: parent.width * (bulkMatcher.total > 0 ? bulkMatcher.done / bulkMatcher.total : 0)
                height: parent.height
                radius: 3
                color: Theme.primary
            }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            PillButton {
                objectName: "matchStart"
                implicitHeight: 40
                visible: !bulkMatcher.running && bulkMatcher.done < bulkMatcher.total
                enabled: !bulkMatcher.writing
                icon: "search"
                text: root.started ? qsTr("Continue") : qsTr("Start")
                onClicked: root.search()
            }
            PillButton {
                objectName: "matchStop"
                implicitHeight: 40
                visible: bulkMatcher.running
                filled: false
                text: qsTr("Stop")
                onClicked: bulkMatcher.stop()
            }
            PillButton {
                objectName: "matchAgain"
                implicitHeight: 40
                visible: !bulkMatcher.running && bulkMatcher.filter === "none" && bulkMatcher.none > 0
                filled: false
                icon: "refresh"
                text: qsTr("Look for these again")
                onClicked: bulkMatcher.searchAgain()
            }
            PillButton {
                objectName: "matchUndo"
                implicitHeight: 40
                visible: bulkMatcher.canUndo
                filled: false
                text: qsTr("Undo last write")
                onClicked: root.app.dialog.confirm(qsTr("Put the old tags back?"), qsTr("The songs of the last “Write tags” get the tags they had before."),
                                                   qsTr("Undo"), false, () => bulkMatcher.undo())
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: root.started && bulkMatcher.total > 0
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("Replace names and years that differ")
                      + (root.phone ? "" : "\n" + qsTr("Off: only track numbers are corrected and missing tags filled in"))
                color: Theme.textDim
                font.pixelSize: 13
                wrapMode: Text.WordWrap
            }
            ToggleSwitch {
                objectName: "matchReplace"
                checked: bulkMatcher.replaceNames
                onToggled: bulkMatcher.replaceNames = checked
            }
        }
        // which ones
        Flow {
            Layout.fillWidth: true
            visible: root.started && bulkMatcher.total > 0
            spacing: 6
            Repeater {
                model: [{id: "all", label: qsTr("All")}, {id: "sure", label: qsTr("Clear")}, {id: "check", label: qsTr("To check")}, {id: "none", label: qsTr("Not found")}]
                delegate: Rectangle {
                    id: seg
                    required property var modelData
                    readonly property bool selected: bulkMatcher.filter === modelData.id
                    readonly property int n: modelData.id === "all" ? bulkMatcher.total : modelData.id === "sure" ? bulkMatcher.sure
                                             : modelData.id === "check" ? bulkMatcher.check : bulkMatcher.none
                    objectName: "matchFilter_" + modelData.id
                    width: segLabel.implicitWidth + 26
                    height: 34
                    radius: 17
                    color: selected ? Theme.primaryContainer : segArea.containsMouse ? Theme.cardHigh : Theme.card
                    Label {
                        id: segLabel
                        anchors.centerIn: parent
                        text: seg.modelData.label + "  " + seg.n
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
                            bulkMatcher.filter = seg.modelData.id
                            list.positionViewAtBeginning()
                        }
                    }
                }
            }
        }
    }

    ListView {
        id: list
        objectName: "matchList"
        anchors {
            top: head.bottom
            topMargin: 12
            left: parent.left
            bottom: parent.bottom
        }
        width: Math.min(parent.width - (root.phone ? 0 : 12), 832)
        visible: root.started
        clip: true
        spacing: 6
        boundsBehavior: Flickable.StopAtBounds
        bottomMargin: (root.app ? root.app.barSpace : 12) + (writeBar.visible ? writeBar.height + 12 : 0)
        model: root.visible ? bulkMatcher.rows : null // no covers are loaded for a page nobody sees
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
        WheelScroll { view: list }

        delegate: Rectangle {
            id: row
            required property string key
            required property string title
            required property string artist
            required property int songs
            required property var coverTrackId
            required property string answer
            required property string note
            required property bool ticked
            required property string releaseId
            required property string releaseTitle
            required property string releaseArtist
            required property int releaseYear
            required property int matched
            required property int changes
            required property var trackIds
            readonly property bool found: releaseId.length > 0
            objectName: "matchRow"
            width: list.width - (root.phone ? 0 : 10)
            height: Math.max(68, texts.implicitHeight + 20)
            radius: Theme.radiusM
            color: rowArea.containsMouse ? Theme.cardHigh : Theme.card

            MouseArea {
                id: rowArea
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.app.compareWith(row.trackIds, row.releaseId) // nothing found: search by hand
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 12
                spacing: 12
                Rectangle { // the tick
                    objectName: "matchTick"
                    Layout.preferredWidth: 24
                    Layout.preferredHeight: 24
                    radius: 7
                    opacity: row.found ? 1 : 0.25
                    color: row.ticked ? Theme.primary : "transparent"
                    border.width: 2
                    border.color: row.ticked ? Theme.primary : Theme.textMuted
                    Icon {
                        anchors.centerIn: parent
                        visible: row.ticked
                        name: "check"
                        size: 18
                        color: Theme.textOnPrimary
                    }
                    MouseArea {
                        anchors.fill: parent
                        anchors.margins: -12
                        enabled: row.found
                        cursorShape: Qt.PointingHandCursor
                        onClicked: bulkMatcher.setTicked(row.key, !row.ticked)
                    }
                }
                CoverImage {
                    Layout.preferredWidth: 46
                    Layout.preferredHeight: 46
                    trackId: row.coverTrackId
                    pixels: 128
                    fallbackIcon: "album"
                }
                ColumnLayout {
                    id: texts
                    Layout.fillWidth: true
                    Layout.fillHeight: false
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        text: row.title
                        color: Theme.text
                        font.pixelSize: 15
                        font.weight: Font.Medium
                        elide: Text.ElideRight
                    }
                    Label {
                        Layout.fillWidth: true
                        text: (row.artist.length > 0 ? row.artist : qsTr("Unknown Artist")) + " · " + Theme.songs(row.songs)
                              + (!row.found ? "" : " · " + (row.changes === 0 ? qsTr("no tags to fill in") : row.changes === 1 ? qsTr("1 change") : qsTr("%1 changes").arg(row.changes)))
                        color: Theme.textMuted
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                    Label {
                        objectName: "matchAnswer"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: row.answer === "asking" ? qsTr("Searching…")
                              : row.answer === "none" ? (row.note.length > 0 ? row.note : qsTr("Not found"))
                              : row.answer === "failed" ? row.note
                              : row.found ? [row.releaseTitle, row.releaseArtist, row.releaseYear > 0 ? String(row.releaseYear) : ""]
                                            .filter(x => x.length > 0).join(" · ")
                              : ""
                        color: row.answer === "failed" ? Theme.error : row.found ? Theme.primary : Theme.textMuted
                        font.pixelSize: 13
                        elide: Text.ElideRight
                    }
                    Label {
                        objectName: "matchNote"
                        Layout.fillWidth: true
                        visible: row.answer === "check" && row.note.length > 0
                        text: row.note
                        color: Theme.textDim
                        font.pixelSize: 12
                        wrapMode: Text.WordWrap
                    }
                }
                Icon {
                    name: "chevronRight"
                    size: 22
                    color: Theme.textMuted
                }
            }
        }
    }
    Label {
        anchors.centerIn: list
        visible: list.visible && list.count === 0 && bulkMatcher.total > 0
        text: qsTr("Nothing here.")
        color: Theme.textMuted
        font.pixelSize: 15
    }

    // what is ticked, and the button that writes it
    Rectangle {
        id: writeBar
        visible: root.started && (bulkMatcher.ticked > 0 || bulkMatcher.writing)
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
                objectName: "matchTicked"
                Layout.fillWidth: true
                text: (bulkMatcher.ticked === 1 ? qsTr("1 album") : qsTr("%1 albums").arg(bulkMatcher.ticked)) + " · " + Theme.songs(bulkMatcher.tickedSongs)
                color: Theme.text
                font.pixelSize: 14
                elide: Text.ElideRight
            }
            PillButton {
                objectName: "matchWrite"
                enabled: !bulkMatcher.writing && bulkMatcher.ticked > 0
                text: bulkMatcher.writing ? qsTr("Writing…") : qsTr("Write tags")
                onClicked: root.app.dialog.confirm(qsTr("Write tags into %1 songs?").arg(bulkMatcher.tickedSongs),
                                                   (bulkMatcher.replaceNames ? qsTr("Track numbers are corrected, missing tags filled in, and titles, album names and years replaced with the ones from MusicBrainz.")
                                                                             : qsTr("Track numbers are corrected and missing tags filled in. Names and years you have stay as they are."))
                                                   + " " + qsTr("“Undo last write” puts the old tags back."),
                                                   qsTr("Write tags"), false, () => bulkMatcher.write())
            }
        }
    }
}
